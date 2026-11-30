#pragma once

#include <cstddef>
#include <optional>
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
};

enum class MotionMode { subtle, circle, wander };

std::optional<std::size_t> nextMonitor(
    std::span<const Rect> monitors, Point origin, std::optional<std::size_t> previous);
std::vector<Point> makePath(Rect area, Point origin, MotionMode mode, std::mt19937& random);
Point normalize(Point point, Rect virtualDesktop);

}
