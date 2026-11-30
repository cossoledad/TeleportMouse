# TeleportMouse

Windows 10/11 x64 便携托盘工具。空闲时跨屏移动鼠标，并保持屏幕唤醒。

从 [Releases](https://github.com/cossoledad/TeleportMouse/releases/latest) 下载 ZIP，解压后运行 `TeleportMouse.exe`。点击托盘图标可暂停、切换模式、调整间隔或开启登录自启。

默认间隔 30 秒，键鼠空闲 5 秒后才移动，完成后返回原位。**试运行**会在 2 秒后执行一次。设置保存在同目录的 `TeleportMouse.ini`。

## 构建

需要 CMake、MSVC 和 Windows SDK。

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
cpack --config build/CPackConfig.cmake -C Release -B out
```

ZIP 在 `out`。在 VS Code 安装 C/C++ 扩展后，按 F5 构建并调试。
