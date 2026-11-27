<div align="center">

# 📟 CodexMeter

<p><a href="README.md">English</a> | <strong>简体中文</strong></p>

**把 Codex 剩余额度放到桌面上，一眼读懂，随时可见。**

[![主机](https://img.shields.io/badge/host-Windows-111827?style=flat-square&logo=windows11&logoColor=white)](#compatibility-and-validation)
[![参考硬件](https://img.shields.io/badge/reference%20hardware-ESP32--S3-111827?style=flat-square&logo=espressif&logoColor=white)](#hardware-support)
[![CI](https://github.com/waveshareteam/codex-meter/actions/workflows/ci.yml/badge.svg)](https://github.com/waveshareteam/codex-meter/actions/workflows/ci.yml)
[![ESP-IDF](https://img.shields.io/badge/ESP--IDF-5.5-E7352C?style=flat-square&logo=espressif&logoColor=white)](#development-and-testing)
[![Transport](https://img.shields.io/badge/transport-Wi--Fi%20%7C%20BLE-007AFF?style=flat-square&logo=bluetooth&logoColor=white)](docs/transport.zh-CN.md)
[![License: MIT](https://img.shields.io/badge/license-MIT-34C759?style=flat-square)](LICENSE)

CodexMeter 是一个由主机服务和设备端组成的桌面用量显示项目。当前版本唯一
完成真机验证的参考硬件是 **Waveshare ESP32-S3-Touch-AMOLED-2.16**；Windows
主机读取 ChatGPT 桌面应用内置 Codex 运行时的额度快照，再通过 Wi-Fi 或 BLE
把同一份本地缓存发送到设备。

[快速开始](#quick-start) · [故障排查](docs/troubleshooting.zh-CN.md) ·
[硬件支持](#hardware-support) · [资源占用](#resource-footprint) ·
[屏幕与交互](#display-and-controls) · [传输与安全](docs/transport.zh-CN.md) ·
[开发与测试](#development-and-testing) · [路线图](#roadmap)

</div>

> [!IMPORTANT]
> 本项目显示的是 **Codex / Agent 用量**，不是 ChatGPT Plus/Pro 所有普通
> 聊天模型的统一用量接口。它是社区项目，不是 OpenAI 官方客户端。

## 📸 参考硬件实机

<p align="center">
  <img src="docs/assets/hardware-reference-natural.png" width="520" alt="在自然虚化键盘背景中通过 BLE 连接并显示概览页的 CodexMeter 参考设备实机">
</p>

<p align="center"><sub>Waveshare 参考设备 BLE 实机画面 · 仅轻度修整背景干扰 · 屏幕使用模拟器的 73% / 6d 3h 合成样例，不公开账号用量，也不代表必须订阅某个套餐</sub></p>

## ✨ 项目亮点

| | 能力 | 说明 |
| --- | --- | --- |
| 📊 | 一眼可读 | 圆环呈现主窗口剩余额度，详情页再展示附加模型额度与链路信息 |
| 📡 | 双链路 | Wi-Fi mDNS + HMAC HTTP 拉取，或 Windows Bleak + BLE GATT 推送 |
| 🔒 | 凭据留在本机 | 不把 OpenAI 登录信息、OAuth 令牌或浏览器 Cookie 写进固件或传给设备 |
| 🧭 | 参考硬件集成 | 当前 Waveshare 目标使用 QMI8658 旋转与运动唤醒，并读取 AXP2101 fuel-gauge 数据 |
| 🛟 | 可恢复 | NVS 配网、缓存状态、断线重连，以及 BLE-only 长按 5 秒恢复设置入口 |
| 🧪 | 同源 UI | SDL 模拟器和当前真机目标共用同一份 LVGL UI 源码，先预览，再烧录 |

## 🖥️ 界面预览

<p align="center">
  <img src="docs/assets/ui-overview.png" width="320" alt="概览页显示 73% 额度圆环、电池电量和实时连接状态">
  &nbsp;&nbsp;
  <img src="docs/assets/ui-details.png" width="320" alt="详情页显示周额度、Codex Spark 额度卡片和 Wi-Fi 状态">
</p>

<p align="center"><sub>SDL 模拟器使用合成数据渲染 · 图中的套餐标签仅为示例，不代表订阅要求 · BLE 快照会让两页同步显示 BLE</sub></p>

## 🧩 工作方式

```mermaid
flowchart LR
    A["ChatGPT 登录状态"] --> B["Codex app-server<br/>account/rateLimits/read"]
    B --> C["Windows 主机服务<br/>60 秒上游读取 + 本地缓存"]
    C -->|"Wi-Fi · mDNS + HMAC HTTP"| D["当前参考设备<br/>Waveshare ESP32-S3 · 480 × 480 AMOLED"]
    C -->|"BLE · Bleak + GATT"| D
```

只有 Windows 主机的 app-server poll 会触及 Codex 运行时。默认成功间隔为
**60 秒 + 0–5 秒随机抖动**；ESP32 的 5 秒 Wi-Fi pull 与 BLE helper 的
2 秒检查都只读取主机缓存，不会额外查询 OpenAI。连续失败会按
2 / 4 / 8 / 15 分钟退避。OpenAI 没有公布周期轮询的安全频率，完整边界见
[轮询频率与限流风险](#polling-cadence-and-rate-limit-risk)。

<a id="compatibility-and-validation"></a>

## ✅ 兼容性与验证状态

| 项目 | 当前状态 |
| --- | --- |
| 主机 | Windows 11；ChatGPT 桌面应用已登录可使用 Codex / Agent 用量的账号；Node.js 20+ |
| 参考硬件 | Waveshare ESP32-S3-Touch-AMOLED-2.16；480 × 480 CO5300 AMOLED |
| 固件 | ESP-IDF 5.5.4 与 5.5.5；Waveshare BSP 2.0.1；LVGL 9 |
| 传输 | Wi-Fi HTTP HMAC v2、BLE GATT v1 均已完成同板端到端真机验证 |
| 外设 | QMI8658 自动旋转与运动唤醒、AXP2101 fuel gauge、电池与充电状态 |

<a id="hardware-support"></a>

### 🧩 硬件支持

| 目标 | 状态 | 验证范围 |
| --- | --- | --- |
| Waveshare ESP32-S3-Touch-AMOLED-2.16 | **受支持的参考硬件** | 目前唯一完成显示、主要触摸与翻页路径、QMI8658 移动唤醒、AXP2101、Wi-Fi 与 BLE 真机验证的目标；四方向触摸仍待完整验证 |
| SDL 模拟器 | 仅用于 UI 开发 | 使用正式 LVGL UI，但不验证无线、显示驱动、触摸控制器、IMU、PMIC 或电池硬件 |
| 其他板卡或硬件产品 | 当前尚不支持 | 在支持矩阵更新前，端口必须补齐并验证 BSP、显示、触摸、电源、传感器、配网和传输集成 |

协议层和 UI 层的分离用于降低未来硬件移植成本，但不代表当前已经兼容其他
产品。只有在这里记录了构建、协议行为、UI 输出和真机验证证据后，新目标才会
标记为受支持。

<details>
<summary><strong>展开完整真机验证说明</strong></summary>

- `account/rateLimits/read` 已返回真实 Codex 限额。
- 真机烧录验证通过；显示启动使用 10 行（9,600 B）内部 RAM 单缓冲，避开
  BSP 的 50 行 PSRAM 双缓冲路径。
- 快速重插与连续翻页复测时，概览页和详情页均完整显示、网络持续更新，
  未见 SPI/LCD/DMA 错误。
- 面板初始化阶段先保持黑屏，同步完成首个全屏帧，并在首秒补做全屏无效化，
  避免快速断电重启后只显示 LVGL 局部更新区域。
- QMI8658 方向算法主机测试及 ESP-IDF 构建通过；四方向真机触摸仍待完整验证。
- BLE-only 真机已验证 QMI8658 移动唤醒、持续运动保持亮屏、纯触摸唤醒消费
  当前手势、运动唤醒后第一次触摸直接切页、两页同步显示 `BLE`，以及 Windows
  服务停止和重连时的 `LIVE` → `CACHED` → `LIVE` 状态切换。
- AXP2101 直接读取 fuel-gauge 电量、电池电压、充电和外部供电状态，不使用
  电压线性估算百分比。
- NVS 配网、动态 mDNS、HTTP HMAC v2 与 BLE GATT v1 已完成发现、认证、
  推送和 ACK；硬复位后 BLE 可重新连接。

</details>

公开仓库从经过隐私审查的源码快照开始。后续迭代使用 commit、release 与 tag
记录，不再复制带版本号的目录。

<a id="resource-footprint"></a>

## 📏 资源占用

以下数字是实测参考值，不是最低配置或资源上限。Windows 进程内存会随系统、
Node/Python/Codex 版本、蓝牙驱动和运行时间变化；固件镜像与链接器数据属于
可复现的构建期统计，不能当作设备运行时空闲 heap。

### 🖥️ Windows 主机服务

BLE-only 参考测量在 Windows 11 主机上采集了 31 个一秒样本，窗口约 30.7 秒，
并跨过一次 Codex 刷新、快照更新和 BLE ACK。完整后台树包含隐藏 PowerShell
启动器、Node daemon、Codex app-server 子进程、Python 虚拟环境启动器和
Bleak bridge。电脑型号、处理器拓扑、内存容量、系统 build 与测量日期均已
省略，因为这些信息不是理解结果所必需的。

| 进程 | 平均 Working Set | 平均 Private Bytes | 平均线程 | 平均句柄 |
| --- | ---: | ---: | ---: | ---: |
| PowerShell 隐藏启动器 | 79.2 MiB | 65.5 MiB | 10.0 | 567 |
| Node daemon | 50.3 MiB | 62.2 MiB | 13.0 | 268 |
| Codex app-server | 43.3 MiB | 20.2 MiB | 42.1 | 350 |
| Python venv 启动器 | 4.1 MiB | 0.7 MiB | 1.0 | 60 |
| Python BLE bridge | 42.3 MiB | 23.0 MiB | 7.3 | 286 |
| **完整后台进程树** | **219.1 MiB** | **171.7 MiB** | **73.4** | **1,532** |

Working Set 按进程相加时可能重复计算共享页；Private Bytes 是私有提交量，
也不等同于实际物理常驻内存。不计算保持存活的 PowerShell 包装层时，其余
服务树约为 139.9 MiB Working Set 和 106.1 MiB Private Bytes。

在包含刷新和 BLE ACK 的采样窗口中，五个进程的 CPU 计数变化均低于 Windows
的 15.625 ms 计时步长。因此保守测量上界是小于单核的 0.255%，不能解释成
CPU 绝对为零。包含启动成本的前约 6 分钟共累计约 3 CPU 秒，平均约为单核的
0.85%。整机百分比依赖处理器拓扑，因此不再公开。

| 磁盘项目 | 实测大小 | 正常后台运行是否需要 |
| --- | ---: | --- |
| 项目 `.runtime` | 358.2 MiB | 需要：341.6 MiB Codex runtime + 16.6 MiB BLE venv |
| 仓库文件 | ≈2.88 MiB | 需要；包含源码、文档和参考图片，不含 `.git`、`.runtime` 与构建产物 |
| `firmware/build` | 264.8 MiB | 不需要；可重建的开发产物 |

外部 Node 安装由环境共享，不计入项目独占磁盘空间。正常情况下，上游
读取约每 60–65 秒执行一次；BLE helper 每两秒读取一次本机 loopback 缓存，
但只在快照代际或服务状态变化时写入 BLE，稳定时通常与上游刷新同频。

### 📟 ESP32-S3 固件

当前 BLE-only 配置使用 ESP-IDF 5.5.5 从清理后的构建目录完整重建；完整重建
与此前增量构建得到的尺寸一致。

| 资源 | 当前构建 | 口径 |
| --- | ---: | --- |
| 应用 `.bin` | 1,784,400 B / 1.702 MiB | `firmware/build/codex_usage_meter.bin` |
| factory 应用分区 | 8 MiB | 已用 21.27%；余 6.298 MiB / 78.73% |
| Flash code | 1,095,604 B | 存在 Flash 中的链接 `.text` |
| Flash 只读数据 | 450,948 B | `.rodata` 与 app descriptor |
| 链接期 DIRAM | 260,931 / 341,760 B | 共享 IRAM/DRAM 链接池占 76.35%；余 80,829 B |
| IRAM 可执行段 | 213,883 B | IRAM `.text` 与 vectors |
| 静态 DRAM | 47,048 B | 23,824 B `.data` + 23,224 B `.bss` |
| AMOLED draw buffer | 9,600 B / 9.375 KiB | 启动时动态分配的内部 RAM |
| QMI8658 任务栈 | 4,096 B / 4 KiB | 配置容量，不是实测峰值 |
| Bootloader | 22,272 B / 21.75 KiB | bootloader 区域余 10,496 B |

当前 16 MiB Flash 配置预留 24 KiB NVS、4 KiB PHY 初始化区、8 MiB factory
应用分区和 7 MiB SPIFFS，尾部约 960 KiB 未分区。这里的 7 MiB SPIFFS 是
预留容量，不代表设备已经实际写入了 7 MiB 数据。

目前固件没有记录运行时内部 free heap、历史最低 heap、空闲 PSRAM、各任务
stack high-water mark 或设备 CPU 利用率；准确数据需要增加固件遥测。CPU 的
240 MHz 配置只是工作频率，不是利用率。固定的 9,600 B 显示缓冲和 4,096 B
QMI8658 栈属于额外运行时分配，不包含在上表 47,048 B 静态 DRAM 中。

激活 ESP-IDF 后，可以这样复现固件数据：

```powershell
idf.py -C firmware fullclean
powershell -ExecutionPolicy Bypass -File .\scripts\build-firmware.ps1
idf.py -C firmware size
```

<a id="quick-start"></a>

## 🚀 快速开始

### 📋 准备条件

- Windows 10/11
- 已安装并登录 ChatGPT 桌面应用，并至少打开过一次 Codex
- Node.js 20 或更新版本
- 原生 Windows Python 3.11 或更新版本（仅 BLE 需要，须包含 `pip` 和
  `venv`；不要使用 WSL Python）
- ESP-IDF 5.5 或更新版本（仅从源码编译时需要）
- 构建当前参考固件目标时需要 Waveshare ESP32-S3-Touch-AMOLED-2.16
- USB 数据线
- ESP32 可接入的 2.4 GHz Wi‑Fi；电脑可使用 5 GHz 或网线，只要双方在
  可互访的局域网

### 📥 获取源码

克隆仓库，之后的命令都在项目根目录执行：

```powershell
git clone https://github.com/waveshareteam/codex-meter.git
Set-Location .\codex-meter
```

推荐顺序：准备并验证[主机服务](#host-service) →
[配置固件](#firmware-configuration) → [编译](#development-and-testing) →
[烧录与首次配网](#flashing-and-first-time-provisioning)。只使用 BLE 时不需要让 ESP32 加入家庭
局域网，但首次写入配对令牌仍会临时开启受密码保护的设备设置 AP。
如果某一步失败，建议先按[故障排查](docs/troubleshooting.zh-CN.md)的顺序定位，
不要一开始就修改固件或清空 NVS。

<a id="host-service"></a>

## 🖥️ 主机服务

从 ChatGPT 已安装目录复制同一份内置 Codex 运行时到项目的忽略目录。
这一步不下载另一套 Codex，也不会复制登录凭据。脚本只接受已知
ChatGPT/Codex Appx 中 Authenticode 有效且签名主体为 OpenAI 的运行时；
不会从任意进程、PATH、`bin/` 或 `node_modules` 隐式执行程序：

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\prepare-windows.ps1
```

`-RuntimePath` 可显式选择另一份运行时，但复制前后仍会验证 OpenAI
签名。需要测试开发者自行构建的未签名运行时时，不要放入 `.runtime`；
显式设置 `CODEX_EXECUTABLE` 即表示由开发者自行承担该可执行文件的信任
边界。

先仅在本机启动并验证：

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\start-host.ps1
```

打开：

- 仪表盘：`http://127.0.0.1:8787/`
- 完整数据：`http://127.0.0.1:8787/api/usage`
- ESP32 数据：`http://127.0.0.1:8787/api/device`

注册多个账号后，仪表盘会显示当前账号身份（默认完整邮箱或显式 `-Label`）、profile ID 和 `n/N`
位置；可用“上一个/下一个”按钮切换。页面刷新时会按稳定 profile ID 保持
选择，只有账号被删除时才回退到列表首项。

确认正常后按 `Ctrl+C` 停止，再改为局域网监听：

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\start-host.ps1 -Bind 0.0.0.0
```

Windows 防火墙首次提示时，只允许“专用网络”。不要在公网或不受信任网络
暴露 8787 端口。

### 👥 添加隔离账号

主机最多可轮询 4 个显式注册的账号。每个账号必须使用独立
`CODEX_HOME`，不会复制当前全局 Codex 登录态，也不会让多个账号 worker
共用同一份 `auth.json`：

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\add-account.ps1 `
  -Name personal -Label "PERSONAL" -PlanLabel "PRO 20X"
```

`-Name` 是必填的 1–32 字符稳定 ASCII 本地注册 slug，不能是邮箱。可选 `-Label` 是 1–32 字符的
可打印 ASCII 安全别名（与设备内置字体一致），用于覆盖显示身份；不填时，
主机默认使用 `account/read` 返回的完整邮箱，例如 `user@example.com`。可选
`-PlanLabel` 只覆盖该账号的套餐标签。profile 默认保存在
`%LOCALAPPDATA%\CodexUsageMeter\accounts\<Name>\`，其中 `profile.json` 只放元数据，
凭据位于隔离的 `codex-home\` 中。

注册流程会在该新账号目录下运行官方 `codex login`；请用目标账号完成登录。
脚本**不会**复制全局 `CODEX_HOME`、ChatGPT 桌面应用的认证文件或其他账号的
凭据。使用新的 `-Name` 重复执行即可添加账号。如果不希望设备默认显示完整邮箱，
可使用 `PERSONAL`、`WORK`、`TEAM` 等安全短别名覆盖。认证令牌、Cookie 和 auth 文件内容
绝不会作为标签或发送到设备。账号注册目录中
完全没有显式 profile 目录时，主机为向后兼容仍会把普通默认 `CODEX_HOME` 作为单账号读取；
如果显式 profile 已存在但无效，则会安全失败并在诊断中报告，不会静默使用全局凭据。

服务会监视账号注册表与各自隔离的账号目录。完成新注册，或之后在某个
账号目录里切换登录时，服务会加载变化，但不会把凭据合并到服务自身状态。
daemon 为每个账号保留一个 app-server，所有账号在同一个全局请求节拍下串行
轮询，并按账号分别退避。首次出现或发生变化的 profile 会串行预热；稳态下每个
全局调度 tick 最多按 round-robin 轮询一个到期账号。因此添加账号不会产生 4 个同时
请求，稳态总轮询速率仍不超过每个 tick 一个账号；代价是 N 个账号时，每个账号约
每 N 个 tick 才刷新一次。只有启动、注册或凭据变化会增加一次有上限的串行预热。
OpenAI 并未公布可保证不触发限流或风控的多账号
轮询频率；请仅添加自己有权使用的账号，并选择保守的轮询间隔。

### 📡 选择 Wi-Fi、BLE 或双链路

主机脚本支持四种模式：

| `-Transport` | 主机行为 | 适用场景 |
| --- | --- | --- |
| `wifi` | 提供 HTTP；绑定非回环地址时才发布 mDNS，这是主机脚本默认模式 | 固定可信局域网 |
| `ble` | 只启动 BLE 推送，HTTP 服务强制仅监听 loopback | 无可用局域网或不想开放防火墙端口 |
| `both` | Wi-Fi 与 BLE 同时保持工作 | 明确要求双链路冗余 |
| `auto` | 当前与 `both` 相同，由设备选取最新快照 | 推荐，预留后续自动节能/优先级策略 |

BLE 首次使用前，用原生 Windows Python 创建项目专用虚拟环境并安装固定版本的
Bleak 依赖：

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\prepare-ble-windows.ps1
```

如果电脑安装了多套 Python，可通过 `-PythonPath` 明确选择：

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\prepare-ble-windows.ps1 `
  -PythonPath "C:\Path\To\python.exe"
```

然后任选一种方式启动：

```powershell
# BLE only：不会把 8787 暴露到局域网
powershell -ExecutionPolicy Bypass -File .\scripts\start-host.ps1 `
  -Transport ble

# 推荐：Wi-Fi + BLE，任一链路短暂失败时保留另一条链路
powershell -ExecutionPolicy Bypass -File .\scripts\start-host.ps1 `
  -Bind 0.0.0.0 -Transport auto
```

默认的 app-server 读取间隔是 60 秒，并在每次成功后增加 0–5 秒随机抖动。
主机与启动脚本只接受 60 秒至 24 小时的整数间隔。Wi-Fi/BLE 会继续快速
读取本地缓存，因此上游间隔不会降低链路断线恢复速度。

自定义虚拟环境时可以增加 `-BlePython`。运行后在本机打开
`http://127.0.0.1:8787/api/transports`，可分别查看 Wi-Fi 监听、BLE
扫描/连接和最近 ACK 状态。

BLE 的角色分工与 Clawdmeter 类似，但协议为本项目独立实现：ESP32 是
BLE peripheral/GATT server，Windows 上的 Bleak helper 是 central/client。
广播只用于发现服务，额度、配对令牌及 HMAC 都不放进广播包；额度数据在
建立 GATT 连接后写入 RX characteristic。协议细节见
[`docs/transport.zh-CN.md`](docs/transport.zh-CN.md)。

### 🏷️ 订阅标签与 Pro 5x/20x

`account/read` 会提供 `planType`（例如 `pro`），但它不区分 Pro 5x 与
Pro 20x。`account/rateLimits/read` 还可能提供可选的 `individualLimit`；
OpenAI 将其定义为有效月度 credit limit，而不是 5x/20x entitlement 或
倍数。因此项目只能自动显示 `PRO` 或 `PLUS`，**不能可靠地自动区分 Pro
5x 与 Pro 20x**，也不会根据百分比、重置时间、月度 credit limit 或历史
消耗反推套餐，以免生成看似精确但错误的标签。

如果用户已经从官方账号页面确认套餐，可以明确覆盖设备标签：

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\start-host.ps1 `
  -Transport auto -Bind 0.0.0.0 -PlanLabel "PRO 20X"
```

也可以在当前 PowerShell 会话设置环境变量后启动；命令行 `-PlanLabel`
优先于环境变量：

```powershell
$env:METER_PLAN_LABEL = "PRO 20X"
powershell -ExecutionPolicy Bypass -File .\scripts\start-host.ps1 `
  -Transport auto -Bind 0.0.0.0
```

标签最多 20 个 ASCII 字符，开头和结尾必须是字母或数字，中间允许字母、
数字、空格、`+`、`_`、`-`；发送前统一转为大写。未来只有在 app-server
明确返回可靠 entitlement 字段时，才应增加自动识别。多账号模式下，
传给 `add-account.ps1` 的 `-PlanLabel` 只属于对应账号，并优先于主机级默认值。

### 🔐 主机身份与传输安全

主机首次启动时会生成稳定的主机 ID 和随机配对令牌，保存在当前用户的
本地应用数据目录 `CodexUsageMeter/host.json`。它们不会写入仓库，也不会
包含 OpenAI 登录凭据。本机仪表盘会显示这两个值并提供复制令牌按钮。

局域网监听启用后：

- `/api/device` 对非回环访问要求随机 128 位 nonce 和
  `Authorization: Meter-HMAC <签名>`；主机对实际返回字节再次签名。
  正常 HMAC 请求与响应不会传输配对令牌本身。
- 仪表盘、静态资源、`/api/usage` 和 `/api/host` 仅允许
  `localhost`、`127.0.0.1` 或 `[::1]` 本机访问，并校验 Host 与 Origin
  以阻断 DNS rebinding。
- `/healthz` 可从局域网访问，但只返回协议版本、服务状态及粗粒度的传输
  模式/Wi-Fi/BLE 状态。
- mDNS 发布 `_codex-meter._tcp.local`，TXT 仅包含协议版本、主机 ID、
  设备接口路径和认证类型；配对令牌不会通过 mDNS 广播。

首次或恢复配网时，浏览器会通过设备临时 WPA2 加密热点内的 HTTP 表单提交
令牌，固件随后把它保存到 NVS。正常局域网流量、mDNS、BLE 广播和 BLE
快照帧都不携带令牌。临时热点密码、设置页面和令牌都应按敏感信息保护。

mDNS 默认过滤 link-local、常见 VPN 和虚拟网卡。如果电脑有多块物理网卡，
可在启动前明确指定接口名：

```powershell
$env:METER_MDNS_INTERFACE = "你的局域网接口名"
powershell -ExecutionPolicy Bypass -File .\scripts\start-host.ps1 -Bind 0.0.0.0
```

主机身份文件损坏时服务会停止并报告错误，不会静默生成新令牌导致已配对
设备全部失效。

当前设备链路面向受信任专用局域网。nonce + HMAC-SHA256 防止配对令牌
在网络上传输，拒绝近期重复 nonce，并让设备验证响应确实来自持有密钥的
主机。
但 HTTP 仍不加密额度 JSON，旁路监听者可以看到内容，主动中间人也可以
阻断或转发连接。不要在访客、酒店或其他不受信任网络开放该端口；这类
环境优先等待 USB CDC 后备传输。

BLE 同样复用这份配对令牌：Windows 先验证设备针对 challenge 计算的
`deviceProof`，设备再验证绑定 challenge 与 sequence 的快照 HMAC，并通过 ACK
characteristic 返回处理结果。当前固件未启用 BLE 链路层加密/绑定；HMAC
提供身份与完整性但不提供机密性，附近的被动监听者仍可能看到连接后的额度
JSON。不要把额度内容视为通过 BLE 加密，详细边界见传输文档。

<a id="firmware-configuration"></a>

## ⚙️ 固件配置

正常使用不再需要把 Wi‑Fi 或电脑 IP 编译进固件。公开构建的网络、主机 ID
和配对令牌均为空；设备首次启动后会显示一个带随机密码的设置 Wi‑Fi，并把
最终配置保存到独立的 NVS namespace。`BLE only` 只要求填写配对令牌，Wi‑Fi、
主机 ID 和手工地址均可留空；其他传输模式仍需要 2.4 GHz Wi‑Fi，并需要主机
ID 或手工地址之一。电脑 DHCP 地址变化时，Wi-Fi 链路会按稳定的主机 ID
重新执行 mDNS 发现，无需重新烧录。

如果需要修改亮度、颜色阈值或写入开发板的迁移默认值，可以进入
ESP-IDF 配置：

```powershell
idf.py -C firmware set-target esp32s3
idf.py -C firmware menuconfig
```

`set-target` 只需在首次配置或切换过芯片目标后执行。

进入 `CodexMeter`：

- `Network and host > Usage data transport`：选择 `Auto`、`Wi-Fi only`、
  `BLE only` 或 `Wi-Fi + BLE`。固件默认 `Auto`；当前 `Auto` 与 `Both`
  都同时启动两条链路，并按主机 `capturedAt` 选取最新快照。
- `Network and host` 的其余网络字段只是 factory/development migration
  defaults；NVS 运行时配置优先。手工主机地址仅作为 mDNS 失败后的兜底。
- `Display and appearance`：设置 QMI8658 自动旋转、运动唤醒及采样/防抖
  阈值、正常/待机亮度、自动降亮度时间、额度颜色阈值和回差。运动唤醒有
  独立的灵敏度和活动保持时间，关闭自动旋转后仍可使用；其中 `Battery`
  子菜单可设置 AXP2101 采样周期及低电量/严重低电量阈值。

开发时也可以先启动主机，再用脚本隐藏输入 Wi‑Fi 密码并从本机
`/api/host` 自动读取主机 ID 和配对令牌：

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\configure-firmware.ps1
```

BLE 认证也需要设备 NVS 中已经存在主机配对令牌。全新空白设备即使选择
`BLE only`，也会临时开启一次受密码保护的 Wi-Fi 设置门户来完成配对；此模式
只需粘贴 token，页面上的 Wi-Fi 和主机字段是为将来切换传输保留的可选项。
保存配置并重启后不再启动 Wi-Fi 数据链路。开发构建也可用上述脚本写入
migration default。令牌不会通过 BLE 广播自动配发。

仅在网络阻止 mDNS 时才建议增加手工地址：

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\configure-firmware.ps1 `
  -HostAddress 192.168.1.20
```

这些值会写入被 `.gitignore` 排除的 `firmware/sdkconfig.local` 和当前
`sdkconfig`。它们只用于 NVS 尚未建立时的首次迁移；之后修改 Kconfig
不会覆盖设备内已经保存的配置。

<a id="display-and-controls"></a>

## 🎛️ 屏幕与交互

本节涉及传感器、电池和画面方向的硬件行为，均描述当前 Waveshare 参考设备。
未来端口可以使用不同的传感器、电源遥测和方向适配层，同时保留共享 UI 行为。

首页只保留最常看的信息：剩余额度、窗口、重置时间和连接状态。点击屏幕
切换到详情页，可查看已用比例、附加额度和传输状态；再次点击返回首页。
首页底部和详情页链路卡片使用同一个快照来源，因此 BLE 连接在两页都会显示
`BLE`，不会切页后回退成硬编码的 `Wi-Fi`。两页右上角都会显示板载 AXP2101
报告的电池百分比。闪电符号表示正在充电；
没有接电池但 USB 供电正常时显示 `USB`；读数不可用，或超过六个采样周期
没有有效样本时显示 `--%`，不会把通信错误误报为 0%。

两个页面都会在标题下显示账号身份：默认为 `account/read` 返回的完整邮箱，
或显式设置的安全 `-Label` 覆盖值。有多个账号时，
还会显示 `WORK  |  2/3` 这样的当前位置。短按 GPIO18/板载 Key3 切换到下一个
账号，长按则切换到上一个。只有一个账号时不显示位置，两种按键动作都会
忽略。

不要把板载 Key2 当作“上一个账号”键。该键在这块参考板上会机械联动同时拉低
GPIO0 和 `CHIP_PU`，因此按下会复位 ESP32-S3，也可能进入下载流程。可选的
`CONFIG_METER_EXTERNAL_PREVIOUS_BUTTON_GPIO0` 默认关闭，仅供独立外接按键直接在
GPIO0 与地之间拉低使用；未开启该选项时，固件绝不会把 GPIO0 初始化为运行时按键。

默认 60 秒无触摸且未检测到运动后，亮度从 65% 降到 30%。QMI8658 同时使用
三轴加速度、自适应重力基线和默认 80 mg 阈值。移动已降亮度的设备会恢复
正常亮度，紧接着的第一次触摸就能直接切页；若设备一直静止、是触摸本身
负责唤醒，则只消费这一次手势，不会误切页。设备持续运动时会不断刷新活动
心跳，因此不会调暗；停止运动后还要重新经过完整的静置时间才会调暗。若
待机亮度不低于正常亮度，则自动降亮度被视为关闭。

默认启用板载 QMI8658 自动旋转。加速度方向总体稳定约 600 ms 后才会同时
切换 AMOLED 硬件方向和触摸坐标；期间允许最多 150 ms 的短暂对角抖动。
快速晃动、长时间接近对角线或平放时保持最后确认的方向，按住屏幕时也会
延后旋转。平放时重力传感器无法判断桌面内的朝向，这是加速度计本身的物理
限制。启动时没有预设的已确认方向，QMI8658 第一个稳定结果会覆盖面板的
初始化方向；按本板实测，QMI8658 到逻辑画面方向统一顺时针校正 90°。
板上实测 BSP 的 90°和 270°命令与画面物理方向相反，显示适配层已内部
交换这两个命令，重力方向和触摸逻辑仍使用实际画面方向。

颜色依据“剩余额度”自动变化：

| 剩余额度 | 颜色 | 文案 |
| --- | --- | --- |
| 35%–100% | 绿色 | `PLENTY` |
| 15%–34% | 橙色 | `PAY ATTENTION` |
| 10%–14% | 红色 | `RUNNING LOW` |
| 0%–9% | 红色 | `ALMOST OUT` |

默认值采用已有用量显示项目常用的 35%/15% 两级提醒，再在 10% 增加更明确
的紧急文案；3% 回差用于避免舍入值在边界附近变化时反复闪色。所有阈值都
可在 `menuconfig` 修改。

电池指示采用独立且更克制的状态色：正常放电为灰白色，正在充电或已充满
为绿色，默认 11%–20% 为橙色，0%–10% 为红色。这些电池阈值也可在
`Display and appearance > Battery` 修改。固件只启用电池检测/电压 ADC，
并按 Waveshare 官方要求关闭本板未连接的 TS 测量；不会改写充电电流或
4.2 V 截止电压等充电策略。

<a id="development-and-testing"></a>

## 🧪 开发与测试

### 🖥️ 主机与 BLE

Node 主机不依赖第三方 npm 包。BLE 测试应使用准备脚本创建的 Windows
虚拟环境：

```powershell
npm test
npm run test:docs
.\.runtime\ble-venv\Scripts\python.exe -m unittest discover `
  -s ble\tests -p "test_*.py"
```

### 🖼️ SDL UI 模拟器

模拟器直接编译真机使用的 `firmware/main/meter_ui.c`，适合在烧录前检查
480 × 480 布局、状态和交互。准备 SDL2、CMake 与编译器后执行：

```powershell
cmake -S ui-simulator -B ui-simulator/build -G Ninja `
  -DCMAKE_BUILD_TYPE=Release
cmake --build ui-simulator/build
.\ui-simulator\build\codex_meter_ui_simulator.exe
```

数字键可切换健康、预警、危险、离线与低电量等场景，方向键或点击切页；
完整按键与截图参数见
[`ui-simulator/README.zh-CN.md`](ui-simulator/README.zh-CN.md)。

### 🔧 ESP-IDF 固件

在当前 PowerShell 会话配置 ESP-IDF 环境：

```powershell
$env:IDF_PATH = "你的 ESP-IDF 目录"
$env:IDF_TOOLS_PATH = "匹配的 ESP-IDF tools 目录"
```

如果 ESP-IDF 安装使用了单独的 Python，也可以设置：

```powershell
$env:METER_IDF_PYTHON_PATH = "Python 所在目录"
```

开始编译：

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\build-firmware.ps1
```

首次编译会从 Espressif Component Registry 下载 Waveshare BSP、QMI8658、
LVGL 和显示驱动。生成的固件位于：

```text
firmware/build/codex_usage_meter.bin
```

方向判定和电池显示策略也可以在电脑上单独运行：

```powershell
cmake -S firmware/host_tests -B firmware/host_tests/build
cmake --build firmware/host_tests/build
ctest --test-dir firmware/host_tests/build --output-on-failure
```

<a id="flashing-and-first-time-provisioning"></a>

## 🔥 烧录与首次配网

连接 USB 数据线后查看串口：

```powershell
Get-CimInstance Win32_SerialPort | Select-Object DeviceID,Name
```

烧录并打开串口监视器：

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\flash-firmware.ps1 -Port COM8
```

将 `COM8` 替换为实际端口。使用 `Ctrl+]` 退出 ESP-IDF 串口监视器。
新固件启动日志应出现 `Using 10-line internal-RAM draw buffer`；若没有，
说明设备中仍是旧固件。

### 📶 首次启动配网

使用空白发行配置时，屏幕会显示：

- 设置网络：`Codex-Meter-XXXXXX`
- 本次设备专用的 WPA2 密码
- 配网页面地址：`192.168.4.1`

操作顺序：

1. 先在电脑本机仪表盘复制主机 ID 和配对令牌。
2. 用手机或电脑连接屏幕所示的 `Codex-Meter-XXXXXX`。
3. 浏览器打开 `http://192.168.4.1/`。
4. `BLE only` 只填配对令牌；其他模式填写 2.4 GHz Wi‑Fi、配对令牌，以及
   主机 ID 或手工主机地址之一。
5. 保存后设备自动重启；BLE-only 直接等待已持有同一 token 的主机连接，
   其他模式还会通过 mDNS 找到正确主机。

配网页面同时校验连接的本地 AP 地址、Host/Origin 和页面内设置密钥，
只允许通过设备自身 `192.168.4.0/24` 设置网络提交配置。设置 AP 使用
设备真随机生成并保存在 NVS 的密码；配对令牌不会写入日志、mDNS 或 URL。

如果 Wi‑Fi 配置错误，连续连接失败达到阈值后设备会再次开启设置 AP；
如果主机返回已签名的 401/403，也会立即重开设置 AP；连续找不到主机或
请求失败达到阈值时同样会进入恢复配网。短暂断网仍保留最后一份有效额度
并显示缓存状态。

`BLE only` 在已有 token 后不会自行开放设置入口。若 Windows 的 `host.json`
丢失、主机被替换或需要换 token，请在任一页面持续按住触摸屏 5 秒；这是
仅能在设备旁完成的物理恢复动作，会重新打开同一个受 WPA2 密码和设置密钥
保护的 `Codex-Meter-XXXXXX`。它不会清除旧 token，也不能由远程 BLE 指令
触发。若旧主机此时仍保持 BLE `LIVE`，界面会先保留用量页；关闭旧主机服务
或蓝牙后，已经保存的 AP 名称和密码会显示出来。

如果找不到串口：

1. 按住 BOOT。
2. 插入 USB 数据线。
3. 松开 BOOT。
4. 再次检查串口。

## 🔄 登录后自动启动

先手动完成主机和硬件验证，再安装当前用户的登录启动项：

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\prepare-windows.ps1
# 只使用 Wi-Fi
powershell -ExecutionPolicy Bypass -File .\scripts\install-autostart.ps1 `
  -Transport wifi

# 或准备 BLE 后安装推荐的双链路启动项
powershell -ExecutionPolicy Bypass -File .\scripts\prepare-ble-windows.ps1
powershell -ExecutionPolicy Bypass -File .\scripts\install-autostart.ps1 `
  -Transport auto -IntervalMs 60000 -PlanLabel "PRO 20X"
```

`-PlanLabel` 是可选的；只有已经确认套餐倍数时才填写。`-IntervalMs`
可在 60000–86400000 之间设置，示例使用默认 60 秒。再次运行安装命令会
更新当前用户的启动项。BLE 虚拟环境位于项目的
`.runtime/ble-venv`，移动或删除项目后需要重新准备并安装启动项。

卸载：

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\install-autostart.ps1 -Uninstall
```

日志保存在当前用户的本地应用数据目录下的 `CodexUsageMeter/host.log`；登录
启动时若超过 2 MiB，会轮换为单个 `host.previous.log`，避免长期无限增长。
同一状态目录只允许一个主机实例，重复启动会在接触 Codex 运行时前退出，
避免无意间把配置的查询频率叠加。
自定义 BLE 虚拟环境用于开机启动时，也要向安装脚本传入同一个
`-BlePython <完整路径>`；安装脚本会先确认该文件存在。

## 🧾 数据协议

ESP32 使用 mDNS 找到主机后，以 nonce/HMAC 认证读取
`GET /api/device`。下面是验签后的完整合成示例响应（数据 payload 版本仍为 1）：

```json
{
  "v": 1,
  "status": "ok",
  "capturedAt": 1785283200,
  "nextPollAt": 1785283260,
  "nextPollIn": 60,
  "plan": "pro",
  "planLabel": "PRO 20X",
  "preferred": {
    "primary": {
      "used": 31,
      "remaining": 69,
      "windowMins": 10080,
      "resetsIn": 529996
    }
  },
  "extras": [],
  "accounts": [
    {
      "id": "personal",
      "label": "user@example.com",
      "status": "ok",
      "capturedAt": 1785283200,
      "planLabel": "PRO 20X",
      "preferred": {
        "primary": {
          "remaining": 69,
          "windowMins": 10080,
          "resetsIn": 529996
        }
      },
      "extras": []
    },
    {
      "id": "work",
      "label": "WORK",
      "status": "ok",
      "capturedAt": 1785283140,
      "planLabel": "PLUS",
      "preferred": null,
      "extras": []
    }
  ]
}
```

顶层额度字段为兼容性保留，优先镜像第一个健康且有可显示缓存用量的账号；当前固件
会读取最多 4 个的完整 `accounts` 数组。顶层 `capturedAt` 使用最新的安全轮询/账号代次，
因此任意账号更新和注册表删除都能单调推进传输。主机计算 `resetsIn`，因此 ESP32
不需要 NTP 也能显示重置倒计时。
ESP32 默认每 5 秒读取一次局域网缓存，而 Windows 主机默认每 60 秒向本地
Codex 运行时获取一次新额度；两者互不冲突。界面不显示逐秒主机倒计时，
避免无意义的每秒 AMOLED 重绘。

BLE helper 在同一连接内每 2 秒检查一次本机缓存，只在 `capturedAt`、服务
状态或下一次上游查询时间变化时推送；新连接会先发送当前缓存一次。逐秒
倒计时不会触发推送。这不会增加 app-server 的查询
频率。ESP32 广播自定义 service，
Windows 连接后把与 `/api/device` 等价的 JSON 分片写入 GATT RX，并等待
ACK。广播本身不携带额度。BLE v1 的 UUID、分片和认证约定见
[`docs/transport.zh-CN.md`](docs/transport.zh-CN.md)。

<a id="polling-cadence-and-rate-limit-risk"></a>

## ⏱️ 轮询频率与限流风险

这里有三层互不相同的频率：只有主机 app-server scheduler 会触及本机 Codex 运行时。
首次、新增或发生变化的 profile 会串行读取。稳态下，默认 60 秒的配置间隔是一个全局
tick，每个 tick 最多按 round-robin 轮询一个到期账号。默认下，某个账号连续失败会
独立按 2 / 4 / 8 / 15 分钟退避，所以一个失效登录不会产生并行重试，也不会阻塞健康
账号。ESP32 的 5 秒 Wi-Fi pull 与 BLE helper 的 2 秒检查都只读本地列表缓存，
不会追加 OpenAI 请求。

`account/rateLimits/read` 是 OpenAI 文档化的本机 app-server RPC，不是面向
ChatGPT 用户公开的独立 REST 配额接口。当前 app-server 实现会并行获取主要
usage 和详细 reset-credit 信息，因此一次本机 RPC 也不应简单理解为恰好一次
后端 HTTP 请求；OpenAI 没有公布周期或多账号轮询的安全频率，也没有免限流或其他风控保证。OpenAI
的 Pro 使用说明还提醒，滥用性地自动或程序化提取数据可能
触发防滥用保护；本项目的个人额度展示并没有获得官方例外或安全承诺。
Clawdmeter 也以 60 秒为名义周期，但审计到的 Windows 实现会
在失败后按 5 秒 tick 重试，并且 current main 通过 `max_tokens:1` 的模型
请求读取响应头；本项目使用额度读取 RPC，并在任何读取失败后退避。
Clawdmeter 的 [PR #29 讨论](https://github.com/HermannBjorgvin/Clawdmeter/pull/29#issuecomment-4529772728)
对另一种 API 查询方案有公开限流记录，随后定位到失败后的
[5 秒重试会放大问题](https://github.com/HermannBjorgvin/Clawdmeter/pull/29#issuecomment-4529796805)；
但没有公开封号证据。这也不能得出 OpenAI RPC 或多账号的安全阈值，两者都不
构成官方安全保证。

固件把界面使用的数据模型与 Wi‑Fi/HTTP、BLE GATT 实现分开。后续 USB
CDC 只需提供同一组 snapshot/link 回调，不需要重写 UI。设计取舍见
[`docs/transport.zh-CN.md`](docs/transport.zh-CN.md)。

AXP2101 使用另一条本地 snapshot 回调，不会被主机用量 JSON 覆盖。后台
默认每 5 秒采样一次，UI 线程只读取已发布快照，不在 LVGL 回调里执行 I²C。

<a id="roadmap"></a>

## 🗺️ 路线图

建议按“先验证硬件扩展与可靠性，再增加视觉信息”的顺序演进：

1. **硬件端口准入**：隔离板级显示、触摸、电源、传感器和配网适配层；新端口
   在构建、协议、UI 和真机验证结果写入支持矩阵前保持实验状态。
2. **USB CDC 后备链路**：按 VID/PID 与芯片唯一标识发现设备，解决无
   Wi-Fi、蓝牙被策略禁用或无线环境拥挤的问题；不把动态 COM 口写死。
3. **设备按钮请求刷新**：短按请求主机立即刷新 app-server，长按切页或切换
   传输；主机侧设置去抖、冷却和在途请求合并，避免连续点击放大上游请求。
4. **本地托盘与诊断页**：直观看到上游最后刷新、Wi-Fi/BLE/USB 状态、最近
   ACK 和错误原因，并提供重新扫描、复制诊断摘要和开机启动开关。
5. **趋势与 burn rate**：只在电脑本地保存稀疏历史，设备详情页显示预计
   耗尽时间或最近 24 小时趋势；首页仍保持当前简洁圆环，不堆叠图表。
6. **签名 OTA**：设备检查主机提供的版本清单，只有签名、板型和回滚条件
   全部匹配才更新，同时保留串口恢复路径。
7. **多设备绑定**：为每台设备分配独立密钥和显示名称，主机维护 allowlist、
   撤销与最近在线时间，避免所有设备永久共用一个配对令牌。

主机 HMAC v2 与对应固件必须成对部署或成对回退，否则旧协议固件会收到
HTTP 401。

## ⚠️ 接口稳定性与边界

- `codex app-server` 是 OpenAI 提供并记录的本地接口，
  `account/rateLimits/read` 位于其文档化 schema；但本项目不是 OpenAI 官方
  客户端，仍需跟随所安装 Codex 版本的 schema 与行为变化。
- 当前方案复用 ChatGPT 桌面应用已经保存的登录，不直接调用私有
  ChatGPT 后端路由。
- 合并版 ChatGPT 自己启动的 app-server 使用私有 stdio，外部程序不能直接
  附着；`prepare-windows.ps1` 复制的是同一份已安装二进制，再启动一个只供
  本项目使用的本地进程。
- 若 ChatGPT 更新后运行时不兼容，可运行
  `prepare-windows.ps1 -Force` 重新复制当前版本。

## 🤝 参与贡献

欢迎提交 issue 或 pull request。完整的环境准备、分支约定和测试矩阵见
[CONTRIBUTING.zh-CN.md](CONTRIBUTING.zh-CN.md)。为了让硬件问题可以复现，请同时说明
Windows 版本、开发板型号、ESP-IDF 版本、所用传输模式，以及最小化后的日志
片段。提交前请至少运行与改动对应的 Node、Python BLE 或 firmware host
tests；涉及 UI 时，还应在 SDL 模拟器中检查概览页与详情页。请勿提交
`firmware/sdkconfig`、配对令牌、Wi-Fi 密码、`host.json`、OAuth 信息或本地
运行时文件。安全问题请按 [SECURITY.zh-CN.md](SECURITY.zh-CN.md) 私下报告。
参与协作时请遵守[行为准则](CODE_OF_CONDUCT.zh-CN.md)。

## 📚 参考

- [OpenAI Codex app-server：Rate limits](https://github.com/openai/codex/blob/main/codex-rs/app-server/README.md#7-rate-limits-chatgpt)
- [OpenAI Help：ChatGPT Pro tiers 与使用边界](https://help.openai.com/en/articles/9793128-what-is-chatgpt-pro)
- [Waveshare ESP32-S3-Touch-AMOLED-2.16 官方资料](https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-2.16)
- [Waveshare 官方 ESP-IDF AXP2101 示例](https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-2.16/tree/main/examples/esp-idf/01_AXP2101)
- [Waveshare 官方 ESP-IDF BSP](https://components.espressif.com/components/waveshare/esp32_s3_touch_amoled_2_16)
- [Clawdmeter](https://github.com/HermannBjorgvin/Clawdmeter)
- [Codex Usage Display](https://github.com/jayyao97/codex-usage-display)
- [LimitBeacon 默认提醒阈值](https://github.com/jelicanin/limitbeacon-streamdeck/blob/main/src/domain/settings.ts)
- [Apple Human Interface Guidelines：Color](https://developer.apple.com/design/human-interface-guidelines/color)

本项目采用独立界面和开源系统字体，没有复制 Clawdmeter 的专有字体或角色素材。

## 📄 许可证

本项目采用 [MIT License](LICENSE)。第三方组件及依赖仍遵循各自许可证。
