#include "motion.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>

namespace teleport {
namespace {

int randomBetween(std::mt19937& random, int first, int last)
{
    return std::uniform_int_distribution<int>(first, last)(random);
}

int normalizeAxis(int position, int first, int extent)
{
    // Sample the center of the normalized interval for this physical pixel.
    const auto offset = static_cast<std::int64_t>(position) - first;
    return static_cast<int>(((2 * offset + 1) * 32768) / extent);
}

struct Landing {
    Rect area;
    Point point;
};

std::optional<Landing> chooseLanding(std::span<const Rect> areas, Point origin, std::mt19937& random)
{
    std::vector<double> weights;
    weights.reserve(areas.size());
    for (const Rect area : areas) {
        const double pixels = area.valid() ? static_cast<double>(area.width()) * area.height() : 0;
        weights.push_back(pixels == 1 && area.contains(origin) ? 0 : pixels);
    }
    if (std::ranges::none_of(weights, [](double weight) { return weight > 0; })) {
        return std::nullopt;
    }

    std::discrete_distribution<std::size_t> chooseArea(weights.begin(), weights.end());
    for (;;) {
        const Rect area = areas[chooseArea(random)];
        const Point point{randomBetween(random, area.left, area.right - 1),
                          randomBetween(random, area.top, area.bottom - 1)};
        if (point == origin) {
            continue;
        }

        // Correct for overlapping rectangles so each pixel in the union has equal weight.
        const auto copies = std::ranges::count_if(areas, [point](Rect candidate) {
            return candidate.contains(point);
        });
        if (copies == 1 || std::uniform_int_distribution<std::ptrdiff_t>(1, copies)(random) == 1) {
            return Landing{area, point};
        }
    }
}

}

bool Rect::contains(Point point) const
{
    return point.x >= left && point.x < right && point.y >= top && point.y < bottom;
}

Point Rect::clamp(Point point) const
{
    return {std::clamp(point.x, left, right - 1), std::clamp(point.y, top, bottom - 1)};
}

Rect Rect::intersect(Rect other) const
{
    return {std::max(left, other.left), std::max(top, other.top),
            std::min(right, other.right), std::min(bottom, other.bottom)};
}

std::uint32_t remainingIdleTime(std::uint32_t now, std::uint32_t lastInput, std::uint32_t requiredIdle)
{
    // The Windows input timestamp and the low tick count wrap at the same boundary.
    const auto idle = now - lastInput;
    return requiredIdle - std::min(requiredIdle, idle);
}

std::vector<Point> makePath(
    std::span<const Rect> areas, Point origin, MotionMode mode, std::mt19937& random)
{
    const auto target = chooseLanding(areas, origin, random);
    if (!target) {
        return {};
    }
    const auto [area, landing] = *target;

    std::vector<Point> path{landing};
    const auto add = [&](Point offset) {
        const Point point = area.clamp({landing.x + offset.x, landing.y + offset.y});
        if (point != path.back()) {
            path.push_back(point);
        }
    };

    switch (mode) {
    case MotionMode::subtle:
        add({randomBetween(random, 2, 5), -1});
        add({randomBetween(random, -5, -2), randomBetween(random, 1, 4)});
        add({1, randomBetween(random, -4, -2)});
        add({0, 0});
        break;
    case MotionMode::circle: {
        constexpr std::array<Point, 8> offsets{{
            {-4, 8}, {-12, 12}, {-20, 8}, {-24, 0},
            {-20, -8}, {-12, -12}, {-4, -8}, {0, 0}
        }};
        const int direction = randomBetween(random, 0, 1) == 0 ? 1 : -1;
        const int horizontal = landing.x - area.left < area.right - 1 - landing.x ? -1 : 1;
        for (const Point offset : offsets) {
            add({offset.x * horizontal, offset.y * direction});
        }
        break;
    }
    case MotionMode::wander: {
        Point offset{};
        for (int step = 0; step < 8; ++step) {
            offset.x = std::clamp(offset.x + randomBetween(random, -9, 9), -30, 30);
            offset.y = std::clamp(offset.y + randomBetween(random, -9, 9), -30, 30);
            add(offset);
        }
        break;
    }
    }
    return path;
}

Point normalize(Point point, Rect virtualDesktop)
{
    point = virtualDesktop.clamp(point);
    return {
        normalizeAxis(point.x, virtualDesktop.left, virtualDesktop.width()),
        normalizeAxis(point.y, virtualDesktop.top, virtualDesktop.height())
    };
}

}
