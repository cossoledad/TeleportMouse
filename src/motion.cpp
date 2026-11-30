#include "motion.h"

#include <algorithm>
#include <array>
#include <cstdint>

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

}

bool Rect::contains(Point point) const
{
    return point.x >= left && point.x < right && point.y >= top && point.y < bottom;
}

Point Rect::clamp(Point point) const
{
    return {std::clamp(point.x, left, right - 1), std::clamp(point.y, top, bottom - 1)};
}

std::optional<std::size_t> nextMonitor(
    std::span<const Rect> monitors, Point origin, std::optional<std::size_t> previous)
{
    if (monitors.empty()) {
        return std::nullopt;
    }

    const std::size_t first = previous && *previous < monitors.size()
        ? (*previous + 1) % monitors.size() : 0;
    std::optional<std::size_t> originMonitor;
    for (std::size_t offset = 0; offset < monitors.size(); ++offset) {
        const std::size_t index = (first + offset) % monitors.size();
        if (!monitors[index].contains(origin)) {
            return index;
        }
        originMonitor = index;
    }
    return originMonitor;
}

std::vector<Point> makePath(Rect area, Point origin, MotionMode mode, std::mt19937& random)
{
    if (!area.valid()) {
        return {};
    }

    const int insetX = std::min(96, area.width() / 5);
    const int insetY = std::min(96, area.height() / 5);
    Point landing{
        randomBetween(random, area.left + insetX, area.right - insetX - 1),
        randomBetween(random, area.top + insetY, area.bottom - insetY - 1)
    };
    if (landing == origin) {
        if (landing.x != area.left) {
            --landing.x;
        } else if (area.width() > 1) {
            ++landing.x;
        } else if (area.height() > 1) {
            landing.y += landing.y == area.top ? 1 : -1;
        } else {
            return {};
        }
    }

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
        for (const Point offset : offsets) {
            add({offset.x, offset.y * direction});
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
