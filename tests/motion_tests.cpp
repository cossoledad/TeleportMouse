#include "motion.h"

#include <algorithm>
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

void testIdleDelay()
{
    constexpr std::uint32_t interval = 30000;
    constexpr std::uint32_t actionAt = 23000;
    const auto postponed = interval + remainingIdleTime(interval, actionAt, interval);
    require(postponed == 53000, "Recent input postpones the run by a full interval from that input");
    require(remainingIdleTime(postponed, 52000, interval) == 29000, "New input postpones the run again");
    require(remainingIdleTime(postponed, actionAt, interval) == 0, "The exact idle boundary can run");
    require(remainingIdleTime(postponed + 500, actionAt, interval) == 0, "Past the boundary can run");
    require(remainingIdleTime(25, UINT32_MAX - 24, 100) == 50, "Tick rollover preserves recent input");
}

void testRandomLanding()
{
    constexpr std::array areas{
        Rect{0, 0, 2560, 1440},
        Rect{-1920, -540, 0, 540},
        Rect{500, -1200, 2100, 0}
    };
    std::mt19937 random(817);
    for (const Point origin : {Point{500, 700}, Point{-500, -300}}) {
        std::array<int, areas.size()> visits{};
        for (int run = 0; run < 256; ++run) {
            const auto path = makePath(areas, origin, MotionMode::subtle, random);
            require(!path.empty() && path.front() != origin, "The landing differs from the start");
            const auto target = std::ranges::find_if(areas, [&](Rect area) {
                return area.contains(path.front());
            });
            require(target != areas.end(), "The landing skips gaps between screens");
            ++visits[static_cast<std::size_t>(target - areas.begin())];
            require(std::ranges::all_of(path, [&](Point point) { return target->contains(point); }),
                    "The jitter stays on the selected display");
        }
        require(std::ranges::all_of(visits, [](int count) { return count > 0; }),
                "Every display is reachable, including the one with the original cursor");
    }

    constexpr std::array overlapping{Rect{0, 0, 2, 1}, Rect{1, 0, 4, 1}, Rect{1, 0, 4, 1}};
    std::array<int, 4> visits{};
    for (int run = 0; run < 2000; ++run) {
        const auto path = makePath(overlapping, {-1, 0}, MotionMode::subtle, random);
        require(!path.empty(), "An overlapping layout still has usable targets");
        const Point point = path.front();
        require(point.x >= 0 && point.x < 4 && point.y == 0, "Every target is in the union");
        ++visits[static_cast<std::size_t>(point.x)];
    }
    require(std::ranges::all_of(visits, [](int count) { return count > 400 && count < 600; }),
            "An overlap does not bias the same physical pixel");

    const Rect clip{-2, -2, 2, 2};
    const std::array clipped{Rect{-5, -5, 0, 0}.intersect(clip), Rect{3, 0, 9, 8}.intersect(clip)};
    for (int run = 0; run < 32; ++run) {
        const auto path = makePath(clipped, {-2, -2}, MotionMode::wander, random);
        require(!path.empty() && std::ranges::all_of(path, [&](Point point) {
                    return clipped.front().contains(point);
                }), "The pointer stays inside its clipping rectangle");
    }
}

void testPaths()
{
    constexpr std::array modes{MotionMode::subtle, MotionMode::circle, MotionMode::wander};
    constexpr std::array workAreas{Rect{-1920, -540, 0, 510}, Rect{500, -1200, 2100, -60},
                                   Rect{20, 30, 23, 32}};
    std::mt19937 random(781);
    for (const Rect area : workAreas) {
        const std::array screen{area};
        const Point origin{area.left, area.top};
        for (const MotionMode mode : modes) {
            for (int repeat = 0; repeat < 100; ++repeat) {
                const auto path = makePath(screen, origin, mode, random);
                require(!path.empty() && path.front() != origin, "A run starts with a real jump");
                for (std::size_t index = 0; index < path.size(); ++index) {
                    require(area.contains(path[index]), "A path stays inside the target's work area");
                    require(index == 0 || path[index] != path[index - 1], "Consecutive points differ");
                }
                if (mode == MotionMode::circle) {
                    require(path.front() == path.back(), "The circle closes");
                    const int y = path.front().y;
                    if (area.width() >= 49 && y - area.top >= 12 && area.bottom - 1 - y >= 12) {
                        require(path.size() == 9, "A circle with enough room has every step");
                    }
                }
            }
        }
    }
    require(makePath({}, {0, 0}, MotionMode::subtle, random).empty(), "An empty layout has no target");
    require(makePath(std::array{Rect{0, 0, 0, 12}}, {0, 0}, MotionMode::subtle, random).empty(),
            "An empty work area is rejected");
    require(makePath(std::array{Rect{0, 0, 1, 1}}, {0, 0}, MotionMode::subtle, random).empty(),
            "A one-pixel monitor cannot move a cursor already on that pixel");
    constexpr std::array tiny{Rect{0, 0, 1, 1}, Rect{8, 8, 9, 9}};
    const auto path = makePath(tiny, {0, 0}, MotionMode::subtle, random);
    require(path.size() == 1 && path.front() == Point{8, 8}, "The only available pixel can be selected");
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
    testIdleDelay();
    testRandomLanding();
    testPaths();
    testAbsoluteCoordinates();
}
