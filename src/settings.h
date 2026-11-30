#pragma once

#include "motion.h"

#include <array>
#include <filesystem>

namespace teleport {

inline constexpr std::array intervals{15, 30, 60, 120, 300, 600};

struct Settings {
    bool enabled = true;
    bool keepAwake = true;
    bool returnCursor = true;
    MotionMode mode = MotionMode::subtle;
    int intervalSeconds = 30;
};

std::filesystem::path executablePath();
Settings loadSettings(const std::filesystem::path& path);
bool saveSettings(const std::filesystem::path& path, const Settings& settings);

enum class StartupState { off, current, different };
StartupState startupState(const std::filesystem::path& executable);
long setStartup(const std::filesystem::path& executable, bool enable);

}
