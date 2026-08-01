# 🤝 参与贡献

[English](CONTRIBUTING.md) | **简体中文**

感谢你愿意改进 CodexMeter。项目同时包含 Windows 主机、Python BLE helper、
共享固件策略与 UI，以及硬件专用的设备集成；提交应尽量小而可验证。

## 🧰 开发环境

- Windows 10/11、Node.js 20+
- 原生 Windows Python 3.11+（BLE 相关改动）
- CMake、编译器与 SDL2（UI 模拟器）
- ESP-IDF 5.5+（完整固件构建）

先运行 `scripts/prepare-windows.ps1` 准备本机 Codex 运行时；BLE 开发再运行
`scripts/prepare-ble-windows.ps1`。这两个脚本生成的 `.runtime/` 内容仅供
本机使用，不应提交。

## 🔌 新增硬件支持

Waveshare ESP32-S3-Touch-AMOLED-2.16 是当前受支持的参考目标。新增硬件支持
不应覆盖或暗中削弱该目标的默认行为。硬件端口提交应做到：

- 新增明确的板级目标或 profile，并隔离 BSP、显示、触摸、电源、传感器和
  配网适配层；
- 在硬件条件允许时复用共享的额度快照、活动策略、UI 模型与传输协议；
- 同步提供中英文功能差异、构建烧录步骤和已知限制；
- 尽可能增加主机/构建测试，并对宣称受支持的每项能力记录真机验证；
- 在构建、协议行为、UI 输出和真机结果写入 README 支持矩阵前保持实验状态。

## 🌿 分支与提交

- 从最新 `main` 创建 `feat/<topic>`、`fix/<topic>` 或 `docs/<topic>` 分支。
- 一个提交只处理一个清晰问题，提交信息建议使用 `feat:`、`fix:`、`docs:`、
  `test:` 或 `refactor:` 前缀。
- 不要复制新的版本目录；需要回退点时由维护者创建 checkpoint tag。
- 主机协议与固件协议有配套变化时，应在同一个 pull request 中提交并说明
  兼容性影响。

## ✅ 测试矩阵

按改动范围运行对应检查，并在 pull request 中记录结果：

| 改动范围 | 最小检查 |
| --- | --- |
| Node 主机、协议或轮询 | `npm test` |
| BLE helper | `.\.runtime\ble-venv\Scripts\python.exe -m unittest discover -s ble\tests -p "test_*.py"` |
| 方向、电池与固件纯逻辑 | `cmake` + `ctest`，见 README 的 firmware host tests |
| LVGL UI | 构建并运行 SDL 模拟器，检查概览页、详情页和受影响状态 |
| BSP、Kconfig 或设备传输 | 完整目标构建；对所有受影响硬件目标补充真机验证 |
| 文档 | `npm run test:docs` 和 `git diff --check` |

UI 改动请附模拟器截图；真机问题请说明开发板、ESP-IDF 版本、传输模式和
最小复现步骤。

## 🔐 凭据与隐私

严禁提交 Wi-Fi 密码、配对令牌、`host.json`、OAuth/Cookie、个人额度 JSON、
未脱敏日志或本地 Codex 运行时。特别检查以下忽略内容：

- `.runtime/`
- `.env` 与 `.env.*`
- `host.json`
- `firmware/sdkconfig`、`firmware/sdkconfig.local`
- `%LOCALAPPDATA%\CodexUsageMeter\`
- 含局域网地址、主机 ID 或设备标识的日志和截图

不要把开发工作目录整体压缩后公开，也不要直接把现有 `firmware/build` 二进制
作为公开 Release。公开固件必须在编译期 Wi-Fi 与配对秘密为空的干净环境中
重新构建，并对产物重新执行扫描。

发现安全问题时不要创建公开 issue，请按
[SECURITY.zh-CN.md](SECURITY.zh-CN.md) 私下报告。

## 🔎 Pull request 检查

提交前请确认代码、文档和默认配置保持一致；没有新增快速重试、未认证控制
入口或明文凭据；工作区中没有意外生成物。CI 通过并不替代涉及显示、触摸、
BLE 或电源管理改动的真机验证。

## 🌱 社区规范

参与本项目时请遵守[行为准则](CODE_OF_CONDUCT.zh-CN.md)。涉及个人信息的
行为问题应私下报告，不要把敏感内容放进公开 issue。

## ⚖️ 许可证

本项目采用 [MIT License](LICENSE)。提交贡献即表示你同意按该许可证提供
相关改动；第三方组件及依赖仍遵循各自许可证。
