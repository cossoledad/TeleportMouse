#include "motion.h"
#include "resource.h"
#include "settings.h"

#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <wtsapi32.h>

#include <algorithm>
#include <array>
#include <tuple>
#include <utility>

namespace {

using namespace teleport;

constexpr wchar_t appName[] = L"TeleportMouse";
constexpr wchar_t windowClass[] = L"TeleportMouse.TrayWindow";
constexpr wchar_t mutexName[] = L"Local\\TeleportMouse.Tray.349E6BF2";
constexpr UINT trayMessage = WM_APP + 1;
constexpr UINT_PTR pollTimer = 1;
constexpr UINT_PTR motionTimer = 2;
constexpr DWORD automaticIdleMs = 5000;
constexpr DWORD testIdleMs = 1500;
constexpr DWORD testDelayMs = 2000;

constexpr std::array modeLabels{L"微动", L"绕圈", L"随机游走"};
constexpr std::array intervalLabels{L"15 秒", L"30 秒", L"1 分钟", L"2 分钟", L"5 分钟", L"10 分钟"};
static_assert(intervalLabels.size() == intervals.size());

enum Command : UINT {
    toggleEnabled = 1000,
    runTest,
    toggleReturn,
    toggleAwake,
    toggleStartup,
    repairStartup,
    quit,
    firstMode = 1100,
    firstInterval = 1200
};

struct Monitor {
    HMONITOR handle;
    Rect bounds;
    Rect workArea;
    bool primary;
};

struct Motion {
    std::vector<Point> points;
    Rect desktop;
    Point expectedPosition;
    DWORD lastInput;
    DWORD sentTime = 0;
    std::size_t nextPoint = 0;
};

Rect screenRect(RECT rect)
{
    return {rect.left, rect.top, rect.right, rect.bottom};
}

Rect virtualDesktop()
{
    const int left = GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int top = GetSystemMetrics(SM_YVIRTUALSCREEN);
    return {left, top, left + GetSystemMetrics(SM_CXVIRTUALSCREEN),
            top + GetSystemMetrics(SM_CYVIRTUALSCREEN)};
}

BOOL CALLBACK collectMonitor(HMONITOR handle, HDC, LPRECT, LPARAM data)
{
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (GetMonitorInfoW(handle, &info)) {
        const Rect bounds = screenRect(info.rcMonitor);
        const Rect workArea = screenRect(info.rcWork);
        if (bounds.valid()) {
            auto& monitors = *reinterpret_cast<std::vector<Monitor>*>(data);
            monitors.push_back({handle, bounds, workArea.valid() ? workArea : bounds,
                                (info.dwFlags & MONITORINFOF_PRIMARY) != 0});
        }
    }
    return TRUE;
}

std::vector<Monitor> currentMonitors()
{
    std::vector<Monitor> monitors;
    EnumDisplayMonitors(nullptr, nullptr, collectMonitor, reinterpret_cast<LPARAM>(&monitors));
    std::ranges::sort(monitors, {}, [](const Monitor& monitor) {
        return std::tuple{!monitor.primary, monitor.bounds.left, monitor.bounds.top,
                          monitor.bounds.right, monitor.bounds.bottom};
    });
    return monitors;
}

std::optional<DWORD> lastInputTime()
{
    LASTINPUTINFO input{};
    input.cbSize = sizeof(input);
    if (!GetLastInputInfo(&input)) {
        return std::nullopt;
    }
    return input.dwTime;
}

bool pointerInUse()
{
    constexpr std::array buttons{VK_LBUTTON, VK_RBUTTON, VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2};
    if (std::ranges::any_of(buttons, [](int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; })) {
        return true;
    }

    GUITHREADINFO gui{};
    gui.cbSize = sizeof(gui);
    constexpr DWORD busy = GUI_INMOVESIZE | GUI_INMENUMODE | GUI_SYSTEMMENUMODE | GUI_POPUPMENUMODE;
    return GetGUIThreadInfo(0, &gui) && (gui.hwndCapture || (gui.flags & busy) != 0);
}

void showError(HWND window, const wchar_t* message)
{
    MessageBoxW(window, message, appName, MB_OK | MB_ICONWARNING);
}

class TrayApp {
public:
    TrayApp(HINSTANCE instance, std::filesystem::path executable)
        : instance_(instance),
          executable_(std::move(executable)),
          settingsFile_(executable_.parent_path() / L"TeleportMouse.ini"),
          settings_(loadSettings(settingsFile_))
    {}

    ~TrayApp()
    {
        if (window_) {
            DestroyWindow(window_);
        }
        if (activeIcon_) {
            DestroyIcon(activeIcon_);
        }
        if (pausedIcon_) {
            DestroyIcon(pausedIcon_);
        }
    }

    bool initialize()
    {
        if (FAILED(LoadIconMetric(instance_, MAKEINTRESOURCEW(IDI_TELEPORTMOUSE), LIM_SMALL, &activeIcon_)) ||
            FAILED(LoadIconMetric(instance_, MAKEINTRESOURCEW(IDI_TELEPORTMOUSE_PAUSED), LIM_SMALL, &pausedIcon_))) {
            return false;
        }

        taskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");
        WNDCLASSW klass{};
        klass.lpfnWndProc = dispatch;
        klass.hInstance = instance_;
        klass.lpszClassName = windowClass;
        if (!RegisterClassW(&klass) ||
            !CreateWindowExW(WS_EX_TOOLWINDOW, windowClass, appName, WS_POPUP, 0, 0, 0, 0,
                             nullptr, nullptr, instance_, this) ||
            !SetTimer(window_, pollTimer, 200, nullptr)) {
            return false;
        }

        // The service may not be ready yet when the program starts at sign-in.
        registerSessionNotifications();
        reschedule();
        updateDesktop();
        refreshTray();
        return true;
    }

private:
    static LRESULT CALLBACK dispatch(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
    {
        auto* app = reinterpret_cast<TrayApp*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            const auto* creation = reinterpret_cast<const CREATESTRUCTW*>(lparam);
            app = static_cast<TrayApp*>(creation->lpCreateParams);
            app->window_ = window;
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
        }
        return app ? app->handleMessage(message, wparam, lparam)
                   : DefWindowProcW(window, message, wparam, lparam);
    }

    LRESULT handleMessage(UINT message, WPARAM wparam, LPARAM lparam)
    {
        if (taskbarCreated_ && message == taskbarCreated_) {
            trayAdded_ = false;
            refreshTray();
            return 0;
        }

        switch (message) {
        case trayMessage: {
            const UINT event = version4_ ? LOWORD(lparam) : static_cast<UINT>(lparam);
            if (event == NIN_SELECT || event == NIN_KEYSELECT || event == WM_CONTEXTMENU ||
                (!version4_ && (event == WM_RBUTTONUP || event == WM_LBUTTONUP))) {
                showMenu(event == NIN_KEYSELECT);
            }
            return 0;
        }
        case WM_TIMER:
            if (wparam == pollTimer) {
                poll();
            } else if (wparam == motionTimer) {
                advanceMotion();
            }
            return 0;
        case WM_DISPLAYCHANGE:
            lastMonitor_ = nullptr;
            finishMotion();
            return 0;
        case WM_SETTINGCHANGE:
            if (wparam == SPI_SETWORKAREA) {
                finishMotion();
            }
            break;
        case WM_WTSSESSION_CHANGE:
            sessionChanged(wparam);
            return 0;
        case WM_POWERBROADCAST:
            if (wparam == PBT_APMSUSPEND || wparam == PBT_APMRESUMEAUTOMATIC ||
                wparam == PBT_APMRESUMESUSPEND) {
                suspended_ = wparam == PBT_APMSUSPEND;
                updateDesktop();
                reschedule();
            }
            return TRUE;
        case WM_ENDSESSION:
            if (wparam) {
                DestroyWindow(window_);
            }
            return 0;
        case WM_DESTROY:
            KillTimer(window_, pollTimer);
            KillTimer(window_, motionTimer);
            if (sessionNotifications_) {
                WTSUnRegisterSessionNotification(window_);
            }
            if (powerRequest_) {
                SetThreadExecutionState(ES_CONTINUOUS);
            }
            if (trayAdded_) {
                auto icon = trayData();
                Shell_NotifyIconW(NIM_DELETE, &icon);
            }
            PostQuitMessage(0);
            return 0;
        case WM_NCDESTROY: {
            const HWND window = std::exchange(window_, nullptr);
            SetWindowLongPtrW(window, GWLP_USERDATA, 0);
            return DefWindowProcW(window, message, wparam, lparam);
        }
        }
        return DefWindowProcW(window_, message, wparam, lparam);
    }

    void registerSessionNotifications()
    {
        sessionRetry_ = GetTickCount64() + 5000;
        sessionNotifications_ = WTSRegisterSessionNotification(window_, NOTIFY_FOR_THIS_SESSION) != FALSE;
        if (!sessionNotifications_) {
            return;
        }
        LPWSTR data = nullptr;
        DWORD size = 0;
        if (WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, WTS_CURRENT_SESSION,
                                        WTSConnectState, &data, &size)) {
            if (size >= sizeof(WTS_CONNECTSTATE_CLASS)) {
                disconnected_ = *reinterpret_cast<const WTS_CONNECTSTATE_CLASS*>(data) != WTSActive;
            }
            WTSFreeMemory(data);
        }
    }

    void sessionChanged(WPARAM event)
    {
        switch (event) {
        case WTS_SESSION_LOCK:
        case WTS_SESSION_UNLOCK:
            locked_ = event == WTS_SESSION_LOCK;
            break;
        case WTS_CONSOLE_DISCONNECT:
        case WTS_REMOTE_DISCONNECT:
        case WTS_CONSOLE_CONNECT:
        case WTS_REMOTE_CONNECT:
            disconnected_ = event == WTS_CONSOLE_DISCONNECT || event == WTS_REMOTE_DISCONNECT;
            break;
        default:
            return;
        }
        updateDesktop();
    }

    bool desktopAcceptsInput() const
    {
        BOOL input = FALSE;
        DWORD needed = 0;
        return !locked_ && !disconnected_ && !suspended_ &&
            GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()), UOI_IO,
                                      &input, sizeof(input), &needed) && input;
    }

    void updateDesktop()
    {
        const bool ready = desktopAcceptsInput();
        const bool wantPower = ready && settings_.enabled && settings_.keepAwake;
        if (wantPower != powerRequest_) {
            const EXECUTION_STATE flags = ES_CONTINUOUS |
                (wantPower ? ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED : 0);
            if (SetThreadExecutionState(flags)) {
                powerRequest_ = wantPower;
            }
        }
        if (desktopReady_ != ready) {
            desktopReady_ = ready;
            if (!ready) {
                finishMotion();
            }
            reschedule();
            refreshTray();
        }
    }

    void reschedule()
    {
        nextMotion_ = GetTickCount64() + static_cast<ULONGLONG>(settings_.intervalSeconds) * 1000;
    }

    void poll()
    {
        const ULONGLONG now = GetTickCount64();
        if (!sessionNotifications_ && now >= sessionRetry_) {
            registerSessionNotifications();
        }
        updateDesktop();
        if (!trayAdded_ && now >= trayRetry_) {
            refreshTray();
        }
        if (menuOpen_ || motion_) {
            return;
        }

        const bool manual = testAt_ != 0;
        if (manual) {
            if (now < testAt_) {
                return;
            }
            testAt_ = 0;
        } else if (!settings_.enabled || !desktopReady_ || now < nextMotion_) {
            return;
        }

        const auto lastInput = lastInputTime();
        const DWORD minimumIdle = manual ? testIdleMs : automaticIdleMs;
        if (!desktopReady_ || !lastInput || GetTickCount() - *lastInput < minimumIdle) {
            return;
        }
        reschedule();
        startMotion(*lastInput);
    }

    void startMotion(DWORD lastInput)
    {
        POINT cursor{};
        const Rect desktop = virtualDesktop();
        if (!desktop.valid() || !GetCursorPos(&cursor)) {
            return;
        }

        const Point origin{cursor.x, cursor.y};
        const auto monitors = currentMonitors();
        std::vector<Rect> bounds;
        bounds.reserve(monitors.size());
        std::optional<std::size_t> previous;
        for (const Monitor& monitor : monitors) {
            if (monitor.handle == lastMonitor_) {
                previous = bounds.size();
            }
            bounds.push_back(monitor.bounds);
        }

        const auto target = nextMonitor(bounds, origin, previous);
        if (!target) {
            return;
        }
        auto points = makePath(monitors[*target].workArea, origin, settings_.mode, random_);
        if (points.empty()) {
            return;
        }
        if (settings_.returnCursor && points.back() != origin) {
            points.push_back(origin);
        }
        motion_.emplace(Motion{std::move(points), desktop, origin, lastInput});
        advanceMotion();
        if (motion_) {
            lastMonitor_ = monitors[*target].handle;
        }
    }

    void advanceMotion()
    {
        if (!motion_) {
            return;
        }
        KillTimer(window_, motionTimer);
        auto& motion = *motion_;
        const auto lastInput = lastInputTime();
        POINT cursor{};
        if (!desktopAcceptsInput() || !lastInput || !GetCursorPos(&cursor) || pointerInUse() ||
            (*lastInput != motion.lastInput && *lastInput != motion.sentTime) ||
            Point{cursor.x, cursor.y} != motion.expectedPosition ||
            motion.nextPoint == motion.points.size()) {
            finishMotion();
            return;
        }

        const Point point = motion.points[motion.nextPoint];
        RECT clip{};
        if (!GetClipCursor(&clip) || !screenRect(clip).contains(point)) {
            finishMotion();
            return;
        }

        const Point absolute = normalize(point, motion.desktop);
        INPUT input{};
        input.type = INPUT_MOUSE;
        input.mi.dx = absolute.x;
        input.mi.dy = absolute.y;
        input.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
        input.mi.time = GetTickCount();
        if (SendInput(1, &input, sizeof(input)) != 1) {
            finishMotion();
            return;
        }

        motion.expectedPosition = point;
        motion.lastInput = *lastInput;
        motion.sentTime = input.mi.time;
        ++motion.nextPoint;
        const UINT delay = motion.nextPoint == 1
            ? std::uniform_int_distribution<UINT>(110, 170)(random_)
            : std::uniform_int_distribution<UINT>(55, 100)(random_);
        if (!SetTimer(window_, motionTimer, delay, nullptr)) {
            finishMotion();
        }
    }

    void finishMotion()
    {
        if (!motion_) {
            return;
        }
        KillTimer(window_, motionTimer);
        motion_.reset();
    }

    NOTIFYICONDATAW trayData() const
    {
        NOTIFYICONDATAW icon{};
        icon.cbSize = sizeof(icon);
        icon.hWnd = window_;
        icon.uID = 1;
        return icon;
    }

    void refreshTray()
    {
        auto icon = trayData();
        icon.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
        icon.uCallbackMessage = trayMessage;
        icon.hIcon = settings_.enabled && desktopReady_ ? activeIcon_ : pausedIcon_;
        const wchar_t* tip = settings_.enabled ? appName : L"TeleportMouse · 已暂停";
        wcsncpy_s(icon.szTip, tip, _TRUNCATE);

        if (trayAdded_ && Shell_NotifyIconW(NIM_MODIFY, &icon)) {
            return;
        }
        trayAdded_ = Shell_NotifyIconW(NIM_ADD, &icon) || Shell_NotifyIconW(NIM_MODIFY, &icon);
        trayRetry_ = GetTickCount64() + 2000;
        if (trayAdded_) {
            icon.uVersion = NOTIFYICON_VERSION_4;
            version4_ = Shell_NotifyIconW(NIM_SETVERSION, &icon) != FALSE;
        }
    }

    void showMenu(bool keyboard)
    {
        if (menuOpen_) {
            return;
        }

        POINT anchor{};
        GetCursorPos(&anchor);
        if (keyboard) {
            NOTIFYICONIDENTIFIER id{};
            id.cbSize = sizeof(id);
            id.hWnd = window_;
            id.uID = 1;
            RECT icon{};
            if (SUCCEEDED(Shell_NotifyIconGetRect(&id, &icon))) {
                anchor = {icon.left, icon.top};
            }
        }

        HMENU menu = CreatePopupMenu();
        HMENU modeMenu = CreatePopupMenu();
        HMENU intervalMenu = CreatePopupMenu();
        if (!menu || !modeMenu || !intervalMenu) {
            for (HMENU handle : {menu, modeMenu, intervalMenu}) {
                if (handle) {
                    DestroyMenu(handle);
                }
            }
            return;
        }

        menuOpen_ = true;
        finishMotion();
        const auto startup = startupState(executable_);
        AppendMenuW(menu, MF_STRING, toggleEnabled, settings_.enabled ? L"暂停" : L"继续");
        AppendMenuW(menu, MF_STRING, runTest, L"试运行");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        for (UINT index = 0; index < modeLabels.size(); ++index) {
            AppendMenuW(modeMenu, MF_STRING, firstMode + index, modeLabels[index]);
        }
        CheckMenuRadioItem(modeMenu, firstMode, firstMode + static_cast<UINT>(modeLabels.size()) - 1,
                           firstMode + static_cast<UINT>(settings_.mode), MF_BYCOMMAND);
        for (UINT index = 0; index < intervals.size(); ++index) {
            AppendMenuW(intervalMenu, MF_STRING, firstInterval + index, intervalLabels[index]);
            if (intervals[index] == settings_.intervalSeconds) {
                CheckMenuRadioItem(intervalMenu, firstInterval, firstInterval + index,
                                   firstInterval + index, MF_BYCOMMAND);
            }
        }
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(modeMenu), L"模式");
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(intervalMenu), L"间隔");
        AppendMenuW(menu, MF_STRING | (settings_.returnCursor ? MF_CHECKED : 0), toggleReturn, L"返回原位");
        AppendMenuW(menu, MF_STRING | (settings_.keepAwake ? MF_CHECKED : 0), toggleAwake, L"保持唤醒");
        AppendMenuW(menu, MF_STRING | (startup != StartupState::off ? MF_CHECKED : 0),
                    toggleStartup, L"登录时启动");
        if (startup == StartupState::different) {
            AppendMenuW(menu, MF_STRING, repairStartup, L"更新启动路径");
        }
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, quit, L"退出");

        SetForegroundWindow(window_);
        const UINT selection = TrackPopupMenuEx(menu, TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY,
                                                anchor.x, anchor.y, window_, nullptr);
        PostMessageW(window_, WM_NULL, 0, 0);
        DestroyMenu(menu);
        auto icon = trayData();
        Shell_NotifyIconW(NIM_SETFOCUS, &icon);
        menuOpen_ = false;
        if (selection) {
            onCommand(selection, startup);
        }
    }

    void onCommand(UINT command, StartupState startup)
    {
        if (command == quit) {
            DestroyWindow(window_);
            return;
        }
        if (command == runTest) {
            testAt_ = GetTickCount64() + testDelayMs;
            return;
        }
        if (command == toggleStartup || command == repairStartup) {
            const long result = setStartup(executable_, command == repairStartup || startup == StartupState::off);
            if (result != ERROR_SUCCESS) {
                const std::wstring message = L"自启动设置失败（" + std::to_wstring(result) + L"）。";
                showError(window_, message.c_str());
            }
            return;
        }

        Settings updated = settings_;
        if (command >= firstMode && command < firstMode + modeLabels.size()) {
            updated.mode = static_cast<MotionMode>(command - firstMode);
        } else if (command >= firstInterval && command < firstInterval + intervals.size()) {
            updated.intervalSeconds = intervals[command - firstInterval];
        } else if (command == toggleEnabled) {
            updated.enabled = !updated.enabled;
        } else if (command == toggleReturn) {
            updated.returnCursor = !updated.returnCursor;
        } else if (command == toggleAwake) {
            updated.keepAwake = !updated.keepAwake;
        } else {
            return;
        }

        settings_ = updated;
        testAt_ = 0;
        reschedule();
        updateDesktop();
        refreshTray();
        if (!saveSettings(settingsFile_, settings_)) {
            showError(window_, L"无法保存设置，仅本次有效。");
        }
    }

    HINSTANCE instance_;
    const std::filesystem::path executable_;
    const std::filesystem::path settingsFile_;
    Settings settings_;
    std::mt19937 random_{std::random_device{}()};
    HWND window_ = nullptr;
    HICON activeIcon_ = nullptr;
    HICON pausedIcon_ = nullptr;
    HMONITOR lastMonitor_ = nullptr;
    UINT taskbarCreated_ = 0;
    bool trayAdded_ = false;
    bool version4_ = false;
    bool menuOpen_ = false;
    bool sessionNotifications_ = false;
    bool desktopReady_ = false;
    bool disconnected_ = false;
    bool locked_ = false;
    bool suspended_ = false;
    bool powerRequest_ = false;
    ULONGLONG nextMotion_ = 0;
    ULONGLONG testAt_ = 0;
    ULONGLONG trayRetry_ = 0;
    ULONGLONG sessionRetry_ = 0;
    std::optional<Motion> motion_;
};

}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int)
{
    const HANDLE instanceMutex = CreateMutexW(nullptr, FALSE, mutexName);
    const DWORD mutexStatus = GetLastError();
    if (!instanceMutex) {
        showError(nullptr, L"启动失败。");
        return 1;
    }
    if (mutexStatus == ERROR_ALREADY_EXISTS) {
        CloseHandle(instanceMutex);
        return 0;
    }

    const auto executable = executablePath();
    int result = 1;
    if (!executable.empty()) {
        TrayApp app(instance, executable);
        if (app.initialize()) {
            MSG message{};
            while (GetMessageW(&message, nullptr, 0, 0) > 0) {
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
            result = message.message == WM_QUIT ? static_cast<int>(message.wParam) : 1;
        }
    }
    if (result != 0) {
        showError(nullptr, L"启动失败。");
    }
    CloseHandle(instanceMutex);
    return result;
}
