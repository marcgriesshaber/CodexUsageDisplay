# 🖼️ UI 模拟器

[English](README.md) | **简体中文**

UI 模拟器会在固定 `480 × 480` 的 SDL2 窗口中渲染设备使用的正式 LVGL
界面。它直接编译与固件相同的 [`meter_ui.c`](../firmware/main/meter_ui.c) 和电池
显示策略；`ui-simulator/compat` 仅补充桌面构建所需的 ESP-IDF、FreeRTOS、BSP
计时与亮度兼容桩。

模拟器**不会**请求主机服务、打开串口、扫描 BLE，也不会模拟 QMI8658、AXP2101、
触摸控制器或 AMOLED 显示驱动。它用于检查布局和交互，不是完整的开发板模拟器。

## 📦 环境要求

- CMake 3.20 或更新版本
- Ninja（推荐）
- C/C++ 编译器
- SDL2 2.0 或更新版本，以及 `pkg-config`

Debian/Ubuntu 可以安装 `cmake`、`ninja-build`、`build-essential`、
`libsdl2-dev` 和 `pkg-config`；macOS 可通过 Homebrew 安装对应软件包。Windows
建议使用 MSYS2 UCRT64 或 MinGW64 环境，并为同一套工具链安装 CMake、Ninja、
GCC、SDL2 和 `pkgconf`。

## 🛠️ 编译

在仓库根目录执行：

```text
cmake -S ui-simulator -B ui-simulator/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build ui-simulator/build
```

如果 `firmware/managed_components/lvgl__lvgl` 不存在，CMake 会获取 LVGL
`v9.5.0`。需要完全离线编译时，应保留已经下载好的 managed component 目录。

如果要排除旧构建缓存，不必删除原目录，可以改用 `ui-simulator/build-check`
等新目录重新配置。

## ▶️ 运行与操作

启动编译得到的程序：

```text
ui-simulator/build/codex_meter_ui_simulator
```

使用上述 Ninja 配置时，Windows 命令为：

```powershell
.\ui-simulator\build\codex_meter_ui_simulator.exe
```

点击任意页面，或使用左右方向键，可在简洁概览页与详情页之间切换。按 `C`
切换充电状态。

| 按键 | 场景 |
| --- | --- |
| `1` | 额度充足 |
| `2` | 额度预警 |
| `3` | 额度危险 |
| `4` | 链路离线 |
| `5` | 5 小时主窗口 |
| `6` | 模型专属额度较低 |
| `7` | 低电量 |
| `8` | 没有独立模型额度 |
| `9` | 5 小时额度耗尽 |
| `0` | 周额度耗尽 |
| `S` | 缓存/过期快照 |
| `Y` | 正在同步 |
| `F` | 正在寻找已配对主机 |
| `P` | 需要重新配对 |
| `C` | 切换充电状态 |
| `←` / `→` | 概览页 / 详情页 |

## 📸 导出可重复截图

无需操作窗口即可导出一张 `480 × 480` BMP：

```powershell
New-Item -ItemType Directory -Force .\ui-simulator\screenshots | Out-Null
.\ui-simulator\build\codex_meter_ui_simulator.exe `
  --scenario model-low --page details `
  --screenshot .\ui-simulator\screenshots\model-low.bmp
```

可用场景为 `healthy`、`attention`、`critical`、`cached`、`offline`、
`five-hour`、`model-low`、`battery-low`、`no-secondary`、`five-hour-zero`、
`weekly-zero`、`syncing`、`finding` 和 `pairing`；页面可选 `overview` 或
`details`。

建议在代码审查中用固定场景截图对比布局变化。上面的命令会把生成文件
放入 Git 默认忽略的 `ui-simulator/screenshots/` 目录。

## 🧭 如何判断模拟结果

- SDL 两页都正常，但真机只显示部分画面时，应检查固件版本、串口日志、显示初始化
  和旋转链路；这些硬件层不经过 SDL。
- SDL 同样出现裁切或重叠时，应先修正共用的 `meter_ui.c`，再覆盖相关场景和两页
  进行验证，确认后再烧录。
- 电量和连接状态都是固定测试数据，不代表当前电脑、账号或已连接的开发板。

真机排查步骤见[故障排查指南](../docs/troubleshooting.zh-CN.md#screen-output)。

## 🧩 唯一界面来源

真机和 SDL 共用 [`firmware/main/meter_ui.c`](../firmware/main/meter_ui.c)。布局、
配色、阈值和电池显示都应在固件 UI 中修改，再通过 SDL 预览，不要维护一套仅供
模拟器使用的独立界面。
