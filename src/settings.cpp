#include "settings.h"

#include <windows.h>

#include <algorithm>
#include <fstream>

namespace teleport {
namespace {

constexpr wchar_t settingsSection[] = L"TeleportMouse";
constexpr wchar_t runKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t runName[] = L"TeleportMouse";
constexpr std::size_t runCommandLimit = 260;

std::wstring startupCommand(const std::filesystem::path& executable)
{
    return L"\"" + executable.native() + L"\"";
}

}

std::filesystem::path executablePath()
{
    for (DWORD size = MAX_PATH; size <= 32768; size = std::min<DWORD>(32768, size * 2)) {
        std::wstring buffer(size, L'\0');
        const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), size);
        if (length == 0) {
            break;
        }
        if (length < size) {
            buffer.resize(length);
            return buffer;
        }
        if (size == 32768) {
            break;
        }
    }
    return {};
}

Settings loadSettings(const std::filesystem::path& path)
{
    Settings settings;
    const auto read = [&](const wchar_t* key, int fallback) {
        return GetPrivateProfileIntW(settingsSection, key, fallback, path.c_str());
    };
    settings.enabled = read(L"Enabled", 1) != 0;
    settings.keepAwake = read(L"KeepAwake", 1) != 0;
    settings.returnCursor = read(L"ReturnCursor", 1) != 0;

    const auto mode = read(L"Mode", 0);
    if (mode <= static_cast<unsigned>(MotionMode::wander)) {
        settings.mode = static_cast<MotionMode>(mode);
    }
    const int interval = static_cast<int>(read(L"IntervalSeconds", settings.intervalSeconds));
    if (std::ranges::find(intervals, interval) != intervals.end()) {
        settings.intervalSeconds = interval;
    }
    return settings;
}

bool saveSettings(const std::filesystem::path& path, const Settings& settings)
{
    auto temporary = path;
    temporary += L".tmp." + std::to_wstring(GetCurrentProcessId());
    std::ofstream file(temporary, std::ios::trunc);
    file << "[TeleportMouse]\n"
         << "Enabled=" << settings.enabled << '\n'
         << "KeepAwake=" << settings.keepAwake << '\n'
         << "ReturnCursor=" << settings.returnCursor << '\n'
         << "Mode=" << static_cast<int>(settings.mode) << '\n'
         << "IntervalSeconds=" << settings.intervalSeconds << '\n';
    file.close();
    if (file && MoveFileExW(temporary.c_str(), path.c_str(),
                          MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        return true;
    }
    DeleteFileW(temporary.c_str());
    return false;
}

StartupState startupState(const std::filesystem::path& executable)
{
    wchar_t command[runCommandLimit + 1]{};
    DWORD size = sizeof(command);
    const long result = RegGetValueW(HKEY_CURRENT_USER, runKey, runName,
                                     RRF_RT_REG_SZ, nullptr, command, &size);
    if (result == ERROR_FILE_NOT_FOUND || result == ERROR_PATH_NOT_FOUND) {
        return StartupState::off;
    }
    if (result == ERROR_SUCCESS &&
        CompareStringOrdinal(command, -1, startupCommand(executable).c_str(), -1, TRUE) == CSTR_EQUAL) {
        return StartupState::current;
    }
    return StartupState::different;
}

long setStartup(const std::filesystem::path& executable, bool enable)
{
    if (!enable) {
        const long result = RegDeleteKeyValueW(HKEY_CURRENT_USER, runKey, runName);
        return result == ERROR_FILE_NOT_FOUND || result == ERROR_PATH_NOT_FOUND
            ? ERROR_SUCCESS : result;
    }

    const std::wstring command = startupCommand(executable);
    if (command.size() > runCommandLimit) {
        return ERROR_FILENAME_EXCED_RANGE;
    }
    return RegSetKeyValueW(HKEY_CURRENT_USER, runKey, runName, REG_SZ, command.c_str(),
                           static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)));
}

}
