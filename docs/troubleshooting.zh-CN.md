# 🧰 故障排查

[English](troubleshooting.md) | **简体中文**

以下命令默认在 Windows 的仓库根目录执行。建议严格按“主机快照 → 当前传输 →
设备显示”的顺序定位，避免显示或无线链路的表象掩盖更早发生的主机服务故障。

硬件专用步骤目前描述受支持的 Waveshare 参考目标。未来端口应补充自己的板级
诊断说明，不应覆盖这些已经验证的步骤。

## 🩺 快速定位

修改固件前先检查三个本机接口：

```powershell
curl.exe -i http://127.0.0.1:8787/healthz
curl.exe -i http://127.0.0.1:8787/api/usage
curl.exe -i http://127.0.0.1:8787/api/transports
```

| 结果 | 含义 | 下一步 |
| --- | --- | --- |
| 无法连接 8787 端口 | 主机没有监听该端口 | [主机进程与开机启动](#host-autostart) |
| `/api/usage` 返回 503 | 尚无可用额度快照；启动读取期间 `/healthz` 为 200，读取最终失败后为 503 | [主机 503 或没有快照](#host-503) |
| `/api/usage` 返回 200，但设备数据过期 | 主机缓存正常，应单独检查 Wi‑Fi 或 BLE | [Wi‑Fi](#wifi) 或 [BLE](#ble) |
| SDL 正常但真机异常 | 共用布局正常，应检查硬件链路 | [屏幕输出](#screen-output) |

`/healthz` 特意只公开协议、服务和粗粒度传输状态；`/api/usage` 与
`/api/transports` 只能从本机访问。

<a id="host-503"></a>

## 🧯 主机 503 或没有快照

首次额度读取成功前，`/api/usage` 会返回 HTTP 503，但 JSON 中仍包含
`service.status`、`service.lastError`、`lastPollAt`、`nextPollAt` 和连续失败
次数。先查看错误，不要立即反复重启：

```powershell
curl.exe -i http://127.0.0.1:8787/api/usage
```

服务状态含义如下：

- `starting`：首次读取尚未完成。
- `refreshing`：正在刷新，已有旧快照仍可使用。
- `ok`：最近一次读取成功。
- `stale`：最近一次读取失败，但仍保留旧快照。
- `error`：读取失败且没有任何快照，此时 `/healthz` 返回 503。

如果准备好的运行时不存在或已经失效，重新准备，然后在前台运行主机，以便直接
看到完整错误：

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\prepare-windows.ps1
powershell -ExecutionPolicy Bypass -File .\scripts\start-host.ps1
```

仅在确认没有另一个实例运行时执行。隐藏的登录启动实例会把输出写到：

```powershell
Get-Content "$env:LOCALAPPDATA\CodexUsageMeter\host.log" -Tail 100
```

主机启动时立即读取一次。默认读取失败后依次等待 2、4、8、15 分钟，之后上限保持
15 分钟；`nextPollAt` 才是下一次实际尝试时间。反复重启会绕过退避并额外触发读取，
应只在修复明确原因后重启一次。

## ⏱️ 上游查询与本地刷新

项目有几套用途不同的计时器：

| 行为 | 默认间隔 | 是否访问 Codex 运行时 |
| --- | ---: | --- |
| 主机全局调度 tick；最多读取一个到期账号 | 60 秒，再增加 0–5 秒随机抖动 | 是 |
| ESP32 读取 `/api/device` 的 Wi‑Fi 缓存 | 5 秒 | 否，只读主机缓存 |
| BLE helper 检查 `/api/device` | 2 秒 | 否，只读主机缓存 |
| AXP2101 电量采样 | 5 秒 | 否，仅访问板载 I²C |

N 个健康账号时，每个账号通常约每 N 个主机 tick 刷新一次；启动和新变化的 profile
会串行预热。Wi‑Fi 间隔可在 2–60 秒内配置，但不会改变主机的额度读取频率。BLE 只推送快照
代次发生变化的数据，因此倒计时或快速本地检查不会产生额外 OpenAI/Codex 请求。

主机允许的查询间隔为 60 秒到 24 小时。不要把进程重启当成“立即刷新”按钮，因为
每次新启动都会立刻读取一次。

## 👥 账号注册与设备切换

每个附加账号都应通过独立登录注册：

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\add-account.ps1 `
  -Name work -Label "WORK" -PlanLabel "PRO 20X"
```

账号缺失时，不要通过复制 `%USERPROFILE%\.codex\auth.json` 或其他 profile 的认证
文件来“修复”。每个 profile 都有独立 `CODEX_HOME`；meter 只读取文件元数据来检测
凭据/配置变化，不会解析、复制或记录凭据。显式账号列表最多 4 个；超出的有效
profile 目录会被忽略，不会只发送半截数据。

如果账号缺失或已过期，检查仅限 loopback 的响应：

```powershell
curl.exe http://127.0.0.1:8787/api/usage
curl.exe http://127.0.0.1:8787/api/device
```

先在 `accounts` 中确认预期的稳定 ID 与显示标签，再检查该账号的 `status`、
`lastError`、`lastPollAt`、`nextPollAt` 和失败次数。登录失效或变化时，只会
重建对应账号的 app-server，并把它最后一份正常快照保留为 stale；其他账号继续
工作。连续失败会按该账号自身的正常退避等待，不要反复重启整个 daemon 绕过退避。
无效 profile 目录或第 5 个 profile 会出现在主机诊断中，不会发送到设备。

如果所有注册账号都在等待认证或暂时没有额度，新固件仍会收到各自的 ID、标签与状态，
可以显示账号列表而不会套用其他账号的数字。旧版单账号固件无法理解无数据账号列表，
因此会继续保留最后一份正常快照。

设备默认显示 `account/read` 返回的完整邮箱；显式设置安全 `-Label` 时，屏幕用该别名
覆盖邮箱。认证令牌、Cookie 和 auth 文件内容绝不会显示或发送。当有两个或以上
账号时，短按 GPIO18/板载 Key3 切换到下一个，长按则切换到上一个。列表两端
都会循环；收到新列表后，固件通过稳定账号 ID 保留选中项。只有一个账号时，两种
动作都会被刻意忽略。

板载 Key2 不能作为 GPIO0 选择键：它会同时拉低 GPIO0 与 `CHIP_PU`，导致
ESP32-S3 复位，也可能进入下载流程。除非使用一个独立外接按键直接在 GPIO0 与地之间
拉低，否则应保持 `CONFIG_METER_EXTERNAL_PREVIOUS_BUTTON_GPIO0` 关闭。固件默认不会把 GPIO0
初始化为运行时输入。

## 🧵 重复实例或端口被占用

主机通过 Windows named pipe 锁定当前状态目录。第二个实例会在产生额度读取前报告
`CodexMeter is already running`。可以检查现有进程和监听端口：

```powershell
Get-CimInstance Win32_Process |
  Where-Object { $_.CommandLine -like '*src\daemon.mjs*' } |
  Select-Object ProcessId,CommandLine

Get-NetTCPConnection -LocalPort 8787 -State Listen -ErrorAction SilentlyContinue |
  Select-Object LocalAddress,LocalPort,OwningProcess
```

如果现有进程能正常返回诊断接口，直接使用它，不要再启动一份。如果确认它就是已经
失效的 meter 进程，可在任务管理器中结束这个准确 PID 后再重启。如果 8787 属于其他
软件，应在主机和设备两端一致改用另一个 `-Port`，不要结束身份不明的进程。

<a id="host-autostart"></a>

## 🔄 主机进程与开机启动

这里的自启动是**当前 Windows 用户登录后启动**，并非未登录前运行的系统服务。
检查注册表项：

```powershell
Get-ItemProperty `
  -Path 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run' `
  -Name CodexUsageMeter `
  -ErrorAction SilentlyContinue
```

启动项存在但健康接口不可用时，先检查上面的 `host.log`。移动仓库或 BLE 虚拟环境
后，旧启动项中的绝对路径会失效。应在新位置准备运行时并重新运行安装脚本，它会更新
现有值：

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\prepare-windows.ps1
powershell -ExecutionPolicy Bypass -File .\scripts\prepare-ble-windows.ps1
powershell -ExecutionPolicy Bypass -File .\scripts\install-autostart.ps1 `
  -Transport auto -IntervalMs 60000
```

等待下次登录前先手工验证。移除启动项：

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\install-autostart.ps1 -Uninstall
```

每次登录启动时，如果日志超过 2 MiB，会轮换并保留一个 `host.previous.log`。

<a id="wifi"></a>

## 📡 Wi‑Fi、mDNS 与防火墙

通过局域网传输时，主机必须监听回环地址之外的接口：

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\start-host.ps1 `
  -Bind 0.0.0.0 -Transport wifi
```

准备 BLE 后也可使用 `auto`。然后按以下顺序检查：

1. 本机 `/api/transports` 中的 `wifi.state` 应为 `listening`，`wifi.mdns`
   应为 `advertising`。
2. 用 `ipconfig` 查看电脑当前的局域网 IPv4 地址。
3. 从同一可信局域网的另一台设备打开 `http://<电脑IP>:8787/healthz`。远程访问
   `/api/usage` 得到 403 属于正常设计，因为该接口仅限本机。
4. ESP32 应连接能访问电脑的 2.4 GHz 网络。访客网络或 AP 隔离可能让两端都能
   上网，却无法互相访问。
5. Windows 防火墙询问时，仅允许 8787 端口用于**专用网络**，不要暴露到公网。

mDNS 发布 `_codex-meter._tcp.local`，默认忽略 link-local、常见 VPN 与虚拟网卡。
电脑有多张物理网卡时，可以为本次启动明确指定 Windows 接口：

```powershell
Get-NetAdapter | Select-Object Name,Status,InterfaceDescription
$env:METER_MDNS_INTERFACE = 'Wi-Fi'
powershell -ExecutionPolicy Bypass -File .\scripts\start-host.ps1 `
  -Bind 0.0.0.0 -Transport wifi
```

请替换为实际网卡名，它不一定叫 `Wi-Fi`。网络禁止 mDNS 时，可以在设备受保护的
设置页中填写电脑局域网地址作为手工主机。开发用 `configure-firmware.ps1` 写入的
只是迁移默认值，不会覆盖已经保存在设备 NVS 中的配置。

固件默认在连续 6 次主机发现/请求失败或 8 次 Wi‑Fi 断开后打开受保护的恢复热点，
同时继续重试已有连接。能够通过当前密钥验证签名的 HTTP 401/403 会立即进入恢复；
普通的旧 token 不匹配无法通过验签，因此会在累计 6 次失败后进入恢复。请使用屏幕
显示的凭据，这两个次数阈值可在 `menuconfig` 调整。

<a id="ble"></a>

## 🔵 BLE 无法进入 `synced`

先准备固定依赖版本的原生 Windows Bleak 环境，再启动带 BLE 的模式：

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\prepare-ble-windows.ps1
powershell -ExecutionPolicy Bypass -File .\scripts\start-host.ps1 -Transport ble
```

双链路使用 `-Bind 0.0.0.0 -Transport auto`。随后检查：

```powershell
curl.exe http://127.0.0.1:8787/api/transports
```

| BLE 状态 | 含义 |
| --- | --- |
| `unavailable` | 原生 Python/Bleak 运行时缺失或不兼容，应查看 `lastError` |
| `scanning` / `not_found` | 没找到符合服务 UUID 的设备，应检查 Windows 蓝牙与带 BLE 的固件 |
| `connecting` / `connected` / `sending` | 已找到设备，正在完成 GATT 流程 |
| `synced` | 设备完成认证并确认了最新快照 |
| `host_unavailable` | helper 无法读取自己的 loopback 主机接口 |
| `error` / `restarting` | 查看 `lastError`，管理器会按有限退避重试 |

`/api/device` 返回 503 表示还没有快照，已连接的 helper 会等待，不会发送无效数据；
此时应先检查 `/api/usage`。

本协议不使用 Windows 蓝牙 bonding，因此不需要先去 Windows 设置中手工“配对”设备。
这里的“配对”是指设备和主机保存相同 HMAC token。出现
`device hello proof does not match` 表示 token 不一致，常见原因是删除或重新生成了
`%LOCALAPPDATA%\CodexUsageMeter\host.json`。不要把删除该文件当作常规修复；应通过
物理恢复流程，把当前主机 token 重新写入设备。

使用自定义虚拟环境时，手工启动和安装自启动都要通过 `-BlePython` 传入完整
`python.exe` 路径。

## 🛟 BLE-only 恢复与重新配对

BLE-only 固件默认在任意 UI 页面连续按住 5 秒后，打开受密码保护的
`Codex-Meter-XXXXXX` 设置热点；时长可在 3–10 秒配置。这是物理恢复动作，无法通过
BLE 远程触发，也不会删除旧 token。

如果旧主机仍提供 `LIVE` 快照，用量页可能继续遮住设置凭据。先停止旧主机或临时关闭
它的蓝牙链路，再从屏幕读取热点名和随机生成的密码。连接热点并打开
`http://192.168.4.1/`，填写当前 pairing token 后保存。BLE-only 模式无需填写 Wi‑Fi
和主机字段；设备会重启，配对后仍不会启用 Wi‑Fi 数据链路。

token 只能从本机仪表盘或 `/api/host` 读取，绝不能把该接口的完整响应粘贴到公开 issue。

## 🔌 COM 口变化与烧录

重新插拔或进入 bootloader 后，Windows 可能分配新的 COM 编号。固件中没有固定 COM
口。每次烧录前都重新查看：

```powershell
Get-CimInstance Win32_SerialPort |
  Select-Object DeviceID,Name,PNPDeviceID
```

明确传入当前端口：

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\flash-firmware.ps1 -Port COM8
```

将 `COM8` 替换为实际结果。脚本会编译、烧录并打开 ESP-IDF monitor；按 `Ctrl+]`
退出。没有串口时，按住 **BOOT**、插入 USB 数据线、松开 **BOOT**，然后再次枚举。
任何插拔后都应重新确认，不要假定旧编号仍然有效。

<a id="screen-output"></a>

## 🖼️ 屏幕只显示部分内容或画面异常

先判断问题位于共用 UI 还是开发板链路。用新目录构建 SDL，并导出两页截图：

```powershell
cmake -S ui-simulator -B ui-simulator/build-check -G Ninja `
  -DCMAKE_BUILD_TYPE=Release
cmake --build ui-simulator/build-check
.\ui-simulator\build-check\codex_meter_ui_simulator.exe `
  --scenario healthy --page overview --screenshot overview.bmp
.\ui-simulator\build-check\codex_meter_ui_simulator.exe `
  --scenario healthy --page details --screenshot details.bmp
```

SDL 同样发生裁切或重叠时，应修正共用的
[`meter_ui.c`](../firmware/main/meter_ui.c)，并按[模拟器说明](../ui-simulator/README.zh-CN.md)
覆盖其他场景。SDL 正常时，应确认真机确实运行新镜像：当前版本启动日志包含
`Using 10-line internal-RAM draw buffer`。重新枚举 COM、再次烧录，并保留面板初始化与
旋转前后的 monitor 输出。

当前固件每次硬件旋转成功后都会使整个活动页面失效并立即完整刷新。如果异常只在旋转
后发生，请提供 `Display and touch rotation ...` 或
`Could not rotate display ...` 附近的日志。排查布局时不要直接 `erase-flash` 或清除
NVS，这也会删除设备配网信息。

## 🧭 QMI8658 方向

自动旋转默认开启。把设备竖直并稳定保持约 600 ms；平放、快速移动、接近对角线或手指
仍按住屏幕时，固件会有意保留上一次确认方向。启动后的第一组稳定数据会建立初始方向。

串口中可关注：

```text
Auto rotation enabled (31.25 Hz IMU, 50 ms sample, 600 ms stability)
Stable gravity orientation: sensor=..., display=... degrees
Display and touch rotation initialized to ... degrees
```

`QMI8658 init failed`、`QMI8658 read failed` 或反复提示没有新采样，说明问题位于
传感器链路而不是 UI。当前板级映射会把传感器方向统一顺时针修正 90°；针对实测面板，
显示适配器还会交换 BSP 的 90°/270° 命令。如果四个物理方向仍一致偏转，应先逐一记录
物理方向、日志 sensor 方向和 display 方向，再修改映射，避免凭感觉反复叠加补偿。

无需开发板即可运行方向策略测试：

```powershell
cmake -S firmware/host_tests -B firmware/host_tests/build
cmake --build firmware/host_tests/build
ctest --test-dir firmware/host_tests/build --output-on-failure
```

若要生成固定方向的诊断固件，可在 `menuconfig` 的
`CodexMeter > Display and appearance` 中关闭
`Rotate display automatically with QMI8658`，重新编译后对比，从而把旋转问题与普通显示
异常分开。

## 🔋 AXP2101 电量显示

默认每 5 秒采样一次：

- 百分比来自 AXP2101 fuel gauge。
- 闪电符号表示正在充电。
- `USB` 表示检测到外部供电，但没有检测到电池。
- `--%` 表示读数不可用或超过 6 个采样周期没有更新，并不代表 0%。

monitor 首先应出现 `AXP2101 detected; sampling every 5 seconds`，状态变化时还会出现
`Battery ...` 或 `Battery not detected ...`。`Unexpected PMIC chip ID`、
`AXP2101 sample failed` 或 `Battery monitor unavailable; quota display continues`
可以把问题定位到 PMIC/I²C；即使电量监控失败，额度显示仍应继续工作。

固件只启用电池检测和电池电压测量，不会改写充电电流或终止电压策略。SDL 模拟器使用
固定测试值，不能验证实际电池或 AXP2101 硬件。

## 🔐 安全分享诊断信息

不要公开以下文件或原始响应：

- `%LOCALAPPDATA%\CodexUsageMeter\host.json`
- `http://127.0.0.1:8787/api/host`
- `firmware/sdkconfig`、`firmware/sdkconfig.local` 或 `firmware/sdkconfig.old`
- 显示临时设置热点密码的设备截图

这些内容可能包含 HMAC pairing token、Wi-Fi 凭据或其他设备配置。
没有显式 `-Label` 覆盖时，`/api/usage` 和 `/api/device` 可能包含完整账号邮箱，
并会泄露套餐与额度，两者都应按隐私数据处理。这两个接口不应包含认证令牌、Cookie
或 auth 文件内容。`/api/transports` 可能包含 BLE 地址，日志也可能带有本机用户名、路径、IP、SSID 或错误
上下文。

公开 issue 首选只附 `/healthz`。确实需要更多信息时，先把账号邮箱、用户名、本地路径、host ID、
pairing token、Wi‑Fi 名称和密码、IP、BLE 地址、额度数值及设置热点密码替换成明确占位符；
与问题时序相关的时间戳和状态名可以保留。
