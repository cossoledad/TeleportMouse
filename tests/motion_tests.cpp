#include "motion.h"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>

namespace {

using namespace teleport;

void require(bool condition, const char* message)
{
    if (!condition) {
        std::cerr << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

void testMonitorRotation()
{
    constexpr std::array monitors{
        Rect{0, 0, 2560, 1440},
        Rect{-1920, -540, 0, 540},
        Rect{500, -1200, 2100, 0}
    };
    require(!nextMonitor({}, {0, 0}, std::nullopt), "An empty layout has no target");
    require(nextMonitor(std::span(monitors).first(1), {2, 2}, {}) == 0,
            "A single display can target itself");
    require(nextMonitor(monitors, {-30, -200}, {}) == 0, "A secondary display can reach the primary");
    require(nextMonitor(monitors, {200, 200}, {}) == 1, "The primary can reach a negative-offset display");
    require(nextMonitor(monitors, {200, 200}, 1) == 2, "Rotation reaches the third display");
    require(nextMonitor(monitors, {200, 200}, 2) == 1, "Rotation skips the cursor's display");
    require(nextMonitor(monitors, {-10, 1000}, {}) == 0, "A cursor in a layout gap has a real target");
    require(nextMonitor(monitors, {0, 0}, 20) == 1, "A stale target is ignored");
}

void testPaths()
{
    constexpr std::array modes{MotionMode::subtle, MotionMode::circle, MotionMode::wander};
    constexpr std::array workAreas{Rect{-1920, -540, 0, 510}, Rect{500, -1200, 2100, -60},
                                   Rect{20, 30, 23, 32}};
    std::mt19937 random(781);
    for (const Rect area : workAreas) {
        const Point origin{area.left, area.top};
        for (const MotionMode mode : modes) {
            for (int repeat = 0; repeat < 100; ++repeat) {
                const auto path = makePath(area, origin, mode, random);
                require(!path.empty() && path.front() != origin, "A run starts with a real jump");
                for (std::size_t index = 0; index < path.size(); ++index) {
                    require(area.contains(path[index]), "A path stays inside the target's work area");
                    require(index == 0 || path[index] != path[index - 1], "Consecutive points differ");
                }
                if (area.width() > 100 && mode == MotionMode::circle) {
                    require(path.size() == 9 && path.front() == path.back(), "The circle closes");
                }
            }
        }
    }
    require(makePath({0, 0, 0, 12}, {0, 0}, MotionMode::subtle, random).empty(),
            "An empty work area is rejected");
    require(makePath({0, 0, 1, 1}, {0, 0}, MotionMode::subtle, random).empty(),
            "A one-pixel monitor cannot move a cursor already on that pixel");
}

void testAbsoluteCoordinates()
{
    constexpr Rect desktop{-3840, -1440, 5120, 2880};
    const auto decode = [](int absolute, int first, int extent) {
        return first + static_cast<int>(static_cast<std::int64_t>(absolute) * extent / 65536);
    };
    for (int x = desktop.left; x < desktop.right; ++x) {
        const Point normalized = normalize({x, 0}, desktop);
        require(normalized.x >= 0 && normalized.x <= 65535, "X stays inside the absolute range");
        require(decode(normalized.x, desktop.left, desktop.width()) == x, "X maps to the original pixel");
    }
    for (int y = desktop.top; y < desktop.bottom; ++y) {
        const Point normalized = normalize({0, y}, desktop);
        require(normalized.y >= 0 && normalized.y <= 65535, "Y stays inside the absolute range");
        require(decode(normalized.y, desktop.top, desktop.height()) == y, "Y maps to the original pixel");
    }
    require(normalize({-10000, 10000}, desktop) == normalize({-3840, 2879}, desktop),
            "Coordinates beyond the desktop are clamped");
}

}

int main()
{
    testMonitorRotation();
    testPaths();
    testAbsoluteCoordinates();
}
