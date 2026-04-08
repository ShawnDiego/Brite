# Studio Brightness Plus Plus — 项目文件分析

## 项目概述

Windows 桌面应用程序，用于在 Windows 系统上控制 Apple Studio Display / Pro Display XDR 的亮度。支持多显示器、自动亮度调节、屏幕显示、系统托盘等功能。

---

## 文件清单

### 构建相关

| 文件 | 说明 |
|------|------|
| `build.bat` | MSVC 构建脚本。自动检测 VS 环境，编译所有源文件，链接为 `bin/studio-brightness-plusplus.exe`。 |

### 头文件 (include/)

| 文件 | 说明 |
|------|------|
| `hid.h` | HID 设备接口定义。包含 `DisplayDevice` 结构体（设备句柄、亮度范围、HID caps）、`DisplayProfile`（已知显示器型号信息）、`hid_enumerate()` 声明。 |
| `resource.h` | Windows 资源 ID 常量。定义菜单项 ID（`IDM_EXIT`、`IDM_OPTIONS` 等）、对话框控件 ID（`IDC_AUTO_BRIGHTNESS`、`IDC_HOTKEY_UP` 等）、图标 ID、热键 ID。 |
| `Settings.h` | 设置结构体 `AppSettings` 声明。包含自动亮度开关、亮度步数、OSD 开关、自定义热键、多显示器链接模式等配置项，以及 `Load()`/`Save()`/`SetStartup()` 方法声明。 |

### 源代码 (src/)

| 文件 | 说明 |
|------|------|
| `main.cpp` | **主程序入口**。注册隐藏窗口和系统托盘图标；初始化 GDI+ 和 COM；处理 RAW INPUT 亮度键事件；管理多显示器状态；实现 ALS（环境光）传感器监听；启动后台工作线程负责设备重连和自动亮度调节；包含"选项"对话框和托盘菜单的完整逻辑。 |
| `hid.cpp` | **HID 设备通信**。通过 SetupAPI 枚举 HID 设备（Apple VID=0x05AC）；匹配已知显示器型号（PID 0x1114/0x1116/0x1118/0x9243）；查找 HID Feature Report 中的亮度控制 Usage（Page 0x0082, Usage 0x0010）；实现 `getBrightness()`/`setBrightness()`/`getBrightnessRange()`；支持通用 Apple 显示器 fallback。 |
| `Settings.cpp` | **设置持久化**。所有选项读写 Windows 注册表 `HKEY_CURRENT_USER\Software\StudioBrightnessPlusPlus`；`Load()` 启动时读取，`Save()` 手动保存；`SetStartup()` 控制开机自启（写入 `...Run` 键）。 |
| `Log.cpp` / `Log.h` | **日志系统**。单例模式，环形缓冲区（最多 2000 条）；`SRWLOCK` 保证线程安全；`Info()`/`Warn()`/`Error()` 记录带时间戳的日志；`GetEntries()` 供 LogWindow 消费；`FormatRecent()` 格式化日志用于剪贴板。 |
| `LogWindow.cpp` / `LogWindow.h` | **日志查看器窗口**。700x460 可变大小窗口；只读多行 Edit 控件，等宽字体（Consolas）；200ms 定时器刷新；"Copy to Clipboard" 按钮复制最近 500 条日志。 |
| `OSDWindow.cpp` / `OSDWindow.h` | **屏幕显示（亮度指示器）**。GDI+ 渲染的圆角进度条；`WS_EX_LAYERED` + `UpdateLayeredWindow` 实现透明背景；`WS_EX_NOACTIVATE` + `WS_EX_TRANSPARENT` 不抢焦点不拦截点击；出现在鼠标所在显示器右下角；2.5 秒后自动隐藏。 |
| `TrayPopup.cpp` / `TrayPopup.h` | **托盘弹出滑块**。左键单击托盘图标弹出；GDI+ 绘制进度条和滑块；支持拖拽调节亮度；`WM_ACTIVATE`（WA_INACTIVE）或 `VK_ESCAPE` 隐藏。 |

### 资源文件

| 文件 | 说明 |
|------|------|
| `studio-brightness-plusplus.ico` | 应用程序图标。 |
| `studio-brightness-plusplus.rc` | Windows 资源脚本。定义 `IDI_MYICON` 图标资源；定义 `IDD_OPTIONS` 对话框（自动亮度/开机自启/OSD/自定义热键/亮度步数/重置按钮）。 |
| `studio-brightness-plusplus.manifest` | Windows 清单 XML。声明 DPI 感知（PerMonitorV2）；依赖 `Microsoft.Windows.Common-Controls`（版本 6.0.0.0）。 |

---

## 核心模块交互关系

```
main.cpp
 ├── 系统托盘图标 (Shell_NotifyIcon)
 ├── RAW INPUT 捕获亮度键 (RegisterRawInputDevices)
 ├── ALS 传感器监听 (ISensorEvents)
 ├── 后台工作线程
 │    ├── hid_enumerate() → hid.cpp
 │    ├── 自动亮度调节 (mapLuxToBrightness)
 │    └── 设备重连检测
 ├── 选项对话框 (DialogBox → OptionsDlgProc)
 ├── 托盘右键菜单
 │    ├── 显示选择 / 链接模式
 │    ├── LogWindow::Show() → LogWindow.cpp
 │    └── OSDWindow::Show() → OSDWindow.cpp
 └── TrayPopup::Show() → TrayPopup.cpp (左键单击)

Settings.cpp ↔ Windows 注册表 (HKEY_CURRENT_USER)
hid.cpp ↔ HID 驱动 (SetupAPI / HidD_*)
Log.cpp ↔ LogWindow.cpp (通过 GetEntries / FormatRecent)
```

---

## 编译依赖

```
cl (MSVC) + 链接:
  hid.lib setupapi.lib shlwapi.lib wbemuuid.lib comctl32.lib
  User32.lib Shell32.lib Gdi32.lib sensorsapi.lib ole32.lib
  Advapi32.lib gdiplus.lib PortableDeviceGuids.lib
```

---

## 数据流简述

1. **启动** → `wWinMain` → 加载设置 → 注册窗口/托盘/热键 → 启动工作线程
2. **设备枚举**（工作线程） → `hid_enumerate()` → 打开 HID 设备 → 获取亮度范围
3. **亮度调节** → 键盘 Fn+F1/F2 或热键 → `adjustBrightnessByStep()` → `SetBrightnessLinked()` → `hid.setBrightness()` → `OSDWindow::Show()`
4. **自动亮度** → ALS 传感器 → `getAmbientLux()` → `mapLuxToBrightness()` → `SetBrightness()`
5. **设置保存** → `AppSettings::Save()` → 写入注册表
