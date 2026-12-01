#pragma once

#include <cstdint>
#include <random>
#include <span>
#include <vector>

namespace teleport {

struct Point {
    int x;
    int y;

    bool operator==(const Point&) const = default;
};

struct Rect {
    int left;
    int top;
    int right;
    int bottom;

    int width() const { return right - left; }
    int height() const { return bottom - top; }
    bool valid() const { return right > left && bottom > top; }
    bool contains(Point point) const;
    Point clamp(Point point) const;
    Rect intersect(Rect other) const;
};

enum class MotionMode { subtle, circle, wander };

std::uint32_t remainingIdleTime(std::uint32_t now, std::uint32_t lastInput, std::uint32_t requiredIdle);
std::vector<Point> makePath(
    std::span<const Rect> areas, Point origin, MotionMode mode, std::mt19937& random);
Point normalize(Point point, Rect virtualDesktop);

}
