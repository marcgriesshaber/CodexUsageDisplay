# 📡 传输方案与协议

[English](transport.md) | **简体中文**

主机始终只从本机 Codex app-server 进程读取额度，并形成精简的账号列表缓存。
最多 4 个隔离账号 profile 可以进入该列表。Wi-Fi 和 BLE 只是把同一代完整列表
送到设备，不会各自查询 OpenAI：

```text
isolated CODEX_HOME ─┐
isolated CODEX_HOME ─┤── serial global scheduler ── Windows account-list cache
isolated CODEX_HOME ─┤                                      │
isolated CODEX_HOME ─┘                     ┌─────────────┴─────────────┐
                                          │                           │
                                   Wi-Fi HTTP pull                BLE GATT push
                                   mDNS + HMAC v2          Bleak central/client
                                          │                           │
                                          └──── transport manager ────┘
                                                       │
                                                usage_snapshot_t
                                                       │
                                                       ▼
                                                       UI
```

固件的 transport manager 只接受完整、校验通过的快照，并按主机生成的
`capturedAt` 选择最新一代。两个来源时间相同时保持当前来源，避免 UI 在
Wi-Fi/BLE 之间无意义跳动。任一来源仍为 `LIVE` 时总链路保持在线；全部
中断后保留最后快照并显示 `STALE`。

`-IntervalMs` 控制一个全局调度 tick：默认 60 秒，允许 60 秒至 24 小时，
再加 0–5 秒随机抖动。首次、新添加或发生变化的 profile 会串行预热。稳态下每个
tick 最多按 round-robin 轮询一个到期账号，不会并行请求所有账号。成功的账号
至少经过配置间隔后才会再次到期。默认配置下，某个账号连续失败后依次等待
2 / 4 / 8 / 15 分钟，与健康账号互不影响。ESP32 Wi-Fi 默认每 5 秒读取主机缓存，
BLE helper 每 2 秒检查 loopback 缓存；后两者都不会增加 OpenAI 请求。

`account/rateLimits/read` 是 OpenAI 文档化的本机 app-server RPC，不是公开
给 ChatGPT 用户直接调用的独立 REST 配额接口。当前官方 app-server 实现会
并行获取主要 usage 和详细 reset-credit 信息，所以一次本机 RPC 也可能对应
多于一次后端 GET。OpenAI 未公布适用于周期或多账号轮询的安全频率，也没有免限流/免风控保证，
因此项目不能承诺“绝不会出现 429”，也不能保证不会出现自动限制或其他管控。
最小间隔、串行请求和按账号退避用来限制请求放大。OpenAI 的 Pro 使用说明还提醒，滥用性地自动或
程序化提取数据可能触发防滥用保护；本项目的个人额度展示没有获得官方
例外。本项目按当前需求采用 60 秒默认值，同时以 60 秒硬下限、成功抖动、
单飞和失败退避限制请求放大；这只是工程取舍，不代表官方认可的安全频率。
对照的
[Clawdmeter commit `4c8f109`](https://github.com/HermannBjorgvin/Clawdmeter/tree/4c8f109dbb1878eceb59f938ba35c73be823bedd)
也以 60 秒为名义周期，但 Windows daemon 仅在 API 和 BLE 写入都
成功后更新 `last_poll`，所以失败后会在下一个 5 秒 tick 再试；其 current
main 还通过 `/v1/messages` 的 `max_tokens:1` 模型请求读取响应头。本项目
没有复用这些行为。Clawdmeter 的
[PR #29 讨论](https://github.com/HermannBjorgvin/Clawdmeter/pull/29#issuecomment-4529772728)
对另一种 API 查询方案有公开限流记录，随后定位到失败后的
[5 秒重试会放大问题](https://github.com/HermannBjorgvin/Clawdmeter/pull/29#issuecomment-4529796805)；
但未查到因轮询而封号的公开报告。该结果也不能确立这个 RPC 或多账号的
安全阈值。

本文描述当前代码中的 BLE v1 字节协议和运行方式；该组合已在 Windows 与
Waveshare ESP32-S3-Touch-AMOLED-2.16 上完成发现、双向持钥证明、分片、
解析和 ACK 的真机端到端验证。

## 👥 隔离账号注册表

每个显式 profile 都应通过注册脚本创建：

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\add-account.ps1 `
  -Name work -Label "WORK" -PlanLabel "PRO 20X"
```

`-Name` 必填，必须是 1–32 字符的非邮箱 ASCII slug，并作为稳定账号 ID。`-Label` 可选，接受
1–32 个设备内置字体支持的可打印 ASCII 字符，是用于覆盖显示身份的安全别名。
不填时，发送到设备的身份默认为 `account/read` 返回的完整邮箱，例如 `user@example.com`。
`-PlanLabel` 是该账号的
可选套餐覆盖值。默认目录为：

```text
%LOCALAPPDATA%\CodexUsageMeter\accounts\<Name>\
├── profile.json       仅包含显示标签和可选套餐标签
└── codex-home\       隔离 CODEX_HOME 与文件凭据存储
```

脚本先创建临时 profile，在隔离目录里强制使用文件凭据，并运行官方
`codex login`；只有登录成功后才发布 profile。它不会复制默认/全局 `auth.json`、
ChatGPT 桌面应用的认证状态或其他 profile 的凭据。注册脚本会拒绝第 5 个
profile；运行时也只接受前 4 个有效 profile，其余有效目录会被报告并忽略。

每个全局调度 tick，主机都会重新协调注册表。它会读取 `profile.json`，但对
`auth.json` 和 `config.toml` 只读文件元数据；不会解析、复制或记录凭据内容。
新 profile 会自动加入请求列表。元数据、凭据或配置指纹变化时，只会重建该 profile
的 app-server，并安排一次新的串行读取。因此，已注册隔离 `CODEX_HOME` 内的变化可以
自动检测；不相关的全局登录切换绝不会被静默复制到显式列表。没有任何有效显式
profile 目录（账号注册表为空）时，保留旧的默认 `CODEX_HOME` 作为单账号读取；
如果显式 profile 已存在但无效，则安全失败并报告，不会静默回退到全局凭据。

显式安全标签优先。如果不填，主机会保存并发送 `account/read` 返回的完整邮箱，
例如 `user@example.com`。认证令牌、Cookie 和 auth 文件内容绝不会被标准化为显示身份，
也不会发送到设备。每个 `accounts[]` 条目会携带稳定 slug、显示身份、状态、采集时间、
套餐标签、主限额与 extras。失败账号可以保留
最后一份正常用量并标记为 `stale`，其他健康账号继续刷新。

固件会在两个页面标题下显示该账号身份。多账号会增加 `WORK | 2/3` 这样的位置；
单账号只显示标签，并关闭列表切换。GPIO18/板载 Key3 短按选下一个，长按至少
700 ms 选上一个。板载 Key2 也会拉低 `CHIP_PU` 并复位芯片，不能当作 GPIO0 输入键。
默认关闭的 `CONFIG_METER_EXTERNAL_PREVIOUS_BUTTON_GPIO0` 仅供独立外接按键直接在 GPIO0
与地之间拉低使用。

## 🔀 传输模式

Windows 主机通过 `start-host.ps1 -Transport <mode>` 选择路径；ESP32 在
`menuconfig > CodexMeter > Network and host > Usage data transport`
独立选择。双方应启用至少一条共同链路。

| 模式 | Windows 主机 | ESP32 固件 |
| --- | --- | --- |
| `wifi` / `Wi-Fi only` | HTTP；绑定非回环地址时才发布 mDNS，不启动 Bleak helper | 只启动 Wi-Fi pull |
| `ble` / `BLE only` | helper 启动，HTTP 强制仅监听 loopback | 只启动 NimBLE peripheral |
| `both` / `Wi-Fi + BLE` | 两条链路同时工作 | 两条链路同时工作 |
| `auto` / `Auto` | 当前与 `both` 相同 | 当前与 `Both` 相同，由 manager 选最新快照 |

`auto` 目前是语义入口，留给后续的功耗和优先级策略；不要把它理解成当前
只启动一条链路。主机脚本默认 `wifi`，固件默认 `Auto`。

BLE helper 只能访问 `http://127.0.0.1:<port>` 的 `/api/host` 和
`/api/device`，并显式禁用 Python 的环境/系统 HTTP 代理，防止含配对令牌的
loopback 响应被错误转交给代理。因此 `ble` 模式即使传入 `-Bind 0.0.0.0`，也会强制把
本机 HTTP 服务收回 loopback；`both`/`auto` 要使用 Wi-Fi 时仍需显式传入
`-Bind 0.0.0.0`。

### 🪟 Windows BLE 准备

BLE 使用原生 Windows Python 3.11+ 和 Bleak。不要用 WSL Python，因为它
不能直接使用本项目依赖的 Windows Bluetooth/WinRT 后端。

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\prepare-ble-windows.ps1
powershell -ExecutionPolicy Bypass -File .\scripts\start-host.ps1 `
  -Transport ble
```

准备脚本检查 `pip` 和 `venv`，然后创建 `.runtime/ble-venv` 并安装固定
版本的 Bleak；其传递依赖由 pip 解析。需要选择解释器或虚拟环境时使用
`-PythonPath`、`-VenvPath`；主机
启动时可用 `-BlePython` 指向另一个已经安装依赖的 Windows Python。

双链路示例：

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\start-host.ps1 `
  -Bind 0.0.0.0 -Transport auto
```

本机诊断接口 `GET /api/transports` 会分别报告 Wi-Fi 与 BLE 的状态、BLE
helper 最近连接设备、最后 ACK 时间和最近错误。它与完整用量接口一样只
允许 loopback 访问。

全新设备必须先得到主机 pairing token。公开空白固件会临时打开受保护的
设置门户：`BLE only` 只要求 token，Wi-Fi、host ID 与手工地址可以为空；
`Auto`/`Both` 仍要求 Wi-Fi，并要求 host ID 或手工地址之一。开发固件也可用
`configure-firmware.ps1` 写入迁移默认值。没有 token 时 BLE 后端保持关闭，
不会通过明文广播自动索取密钥。

### ♻️ BLE-only 配对与物理恢复

保存 token 并重启后，`BLE only` 不再启动 Wi-Fi 数据链路。若 Windows
`host.json` 丢失、换电脑或换 token，设备必须提供一条不依赖旧 token 的恢复
路径；但这条路径不能是未认证的 BLE 控制命令。此板 BSP 声明
`BSP_CAPS_BUTTONS=0`，因此固件使用本地触摸手势：在任一页面持续按住 5 秒，
重新打开密码保护的设置 AP。持续时间可由
`CONFIG_METER_BLE_SETUP_HOLD_SECONDS` 在 3–10 秒间配置。

恢复动作不删除旧配置，只开放原有设置门户。门户仍同时校验随机 WPA2 密码、
页面设置密钥、AP 子网以及 Host/Origin；BLE characteristic 没有打开或清空
配置的命令。若另一条 BLE 会话仍为 `LIVE`，manager 继续显示最新额度并缓存
新 AP 的凭据；该会话断开后，`SETUP` 优先于缓存快照，界面才显示 AP 名称和
密码。这样设置入口不会被旧的 `STALE` 快照遮住，也不会把活跃数据页误降级。

## 🌐 Wi-Fi + HTTP v2

- Windows 用 mDNS 发布 `_codex-meter._tcp.local`，TXT 包含协议版本、
  host ID、接口路径和认证类型，不包含 pairing token。
- 设备只接受 NVS 中目标 host ID 对应的公告；mDNS 失败时才使用手工地址。
- `/api/device` 的每次请求使用新的 128 位 nonce，并以 HMAC-SHA256 认证
  请求和实际响应字节。
- `/api/usage`、`/api/host`、仪表盘和 transport diagnostics 都只允许
  loopback；局域网仅暴露设备接口和精简健康状态。

字节级约定如下；nonce 与签名使用小写十六进制，换行是单字节 LF：

```text
request  = HMAC-SHA256(token,
           "codex-meter-v2\nrequest\n<nonce>\nGET\n/api/device")

bodyHash = SHA256(exactResponseBody)
response = HMAC-SHA256(token,
           "codex-meter-v2\nresponse\n<nonce>\n<status>\n<bodyHash>")
```

请求头使用 `X-Meter-Nonce` 和 `Authorization: Meter-HMAC <request>`；
响应头使用 `X-Meter-Signature: <response>`。响应摘要覆盖实际发送的 JSON
字节，包括主机添加的末尾 LF。

HMAC 提供认证和完整性，但 HTTP payload 仍是明文。Wi-Fi 路径应只开放在
可信专用网络；旁路监听者可能看到额度，中间人也可以阻断或转发请求。
客户端隔离、跨 VLAN、酒店认证网络和严格防火墙都可能阻止 mDNS/HTTP。
恢复 AP 固定使用 `192.168.4.0/24`，若正常 LAN 恰好使用相同子网，可先
断开原网络再进入设置门户，避免 APSTA 路由冲突。

## 🔵 BLE v1

### ↔️ 角色和数据流

ESP32-S3 是 BLE peripheral、advertiser 和 GATT server；Windows Bleak
helper 是 central 和 GATT client。这里的广告是发现机制，不是数据传输：

1. ESP32 广播 service UUID，并在 scan response 中提供
   `Codex Meter-XXXX` 名称。广告里没有额度、token 或认证摘要。
2. Windows 按 service UUID 扫描，建立 BLE 连接并订阅 ACK notification。
3. Windows 读取 ACK characteristic 的 device hello，验证设备针对当前
   16-byte challenge 计算的 `deviceProof`。该 challenge 会在连接、断线和
   每个完整消息处理后轮换；在此之前重复读取 hello 会得到同一 challenge。
4. Windows 从 loopback `/api/device` 读取原始精简 JSON，绑定 challenge
   和 sequence 生成 HMAC stream。
5. helper 根据协商后的 ATT MTU 分片，以 write-with-response 顺序写入 RX
   characteristic。设备完整重组后才验签、解析，并提交给 transport
   manager；manager 再按 `capturedAt` 决定是否替换快照。
6. 设备通过 ACK notification 返回该 sequence 的处理结果并轮换 challenge。
   helper 只在状态为 `ok` 时记录同步成功。

同一连接内，helper 每 2 秒查看本地缓存，仅在 `capturedAt`、服务状态或
`nextPollAt` 变化时推送；逐秒变化的倒计时不参与去重键。新连接建立后会先
发送当前缓存一次。单次快照默认最多发送 3 次，扫描与重连
则持续运行并从 1 秒开始指数退避、封顶 30 秒。它们不会改变 app-server
的配置刷新周期。固件当前最多接受一个 BLE 连接。

### 🆔 UUID

| 用途 | UUID | 属性 |
| --- | --- | --- |
| Codex Meter service | `7c2fcb91-2b88-4d46-8c7a-94f91628d101` | primary service + advertisement |
| RX | `7c2fcb91-2b88-4d46-8c7a-94f91628d102` | write with response |
| ACK / device hello | `7c2fcb91-2b88-4d46-8c7a-94f91628d103` | read + notify |

### 🤝 Device hello 与双向持钥证明

所有整数均为 little-endian。读取 ACK characteristic 时返回 52 bytes：

| Offset | Length | 内容 |
| ---: | ---: | --- |
| 0 | 2 | ASCII `CH` |
| 2 | 1 | 协议版本 `1` |
| 3 | 1 | 保留，当前为 `0` |
| 4 | 16 | 随机 challenge |
| 20 | 32 | device proof |

```text
deviceProof = HMAC-SHA256(token,
              "codex-meter-ble-device-v1\n" || challenge)
```

Windows 必须先验证 device proof，避免把额度发给不知道 token 的伪装
peripheral。随后发往设备的 authenticated stream 为：

```text
payloadMac = HMAC-SHA256(token,
             "codex-meter-ble-v1\n" || challenge ||
             uint32_le(sequence) || exactJsonBytes)

stream = payloadMac || exactJsonBytes
```

设备在首个分片到达时锁定当前 challenge，完整重组后验证 payload HMAC、
分片 sequence、UTF-8 和 JSON schema。每个完整消息处理结束后 challenge
都会轮换，因此已完成消息的旧 authenticated stream 不能在新 challenge
下再次通过 HMAC。sequence 只用于同一消息的分片一致性和 ACK 关联；当前
固件不维护跨消息单调序列窗口。ACK 本身是状态回执，不是第三个独立 HMAC；
安全性来自此前双向持钥证明和快照 HMAC。

### 🧩 分片

每次 RX write 的前 12 bytes 是固定 header：

| Offset | Length | 内容 |
| ---: | ---: | --- |
| 0 | 2 | ASCII `CM` |
| 2 | 1 | 协议版本 `1` |
| 3 | 1 | flags：`0x01` first，`0x02` last |
| 4 | 4 | sequence |
| 8 | 2 | 当前 data 在 stream 中的 offset |
| 10 | 2 | 完整 stream 长度 |
| 12 | variable | stream data |

分片必须连续、offset 精确递增，并且 first/last 与边界一致。设备的完整
stream 上限是 **2048 bytes**，其中包含 32-byte HMAC，因此当前 JSON
最多 2016 bytes；超限直接返回 `too_large`，不会截断。helper 优先使用
协商 MTU 的 `MTU - 3` 作为单次 ATT payload，无法获知时退回 MTU 23
可用的 20 bytes。

ACK 固定为 8 bytes：

```text
"AK" || version_u8 || status_u8 || uint32_le(sequence)
```

状态值为：`0 ok`、`1 bad_frame`、`2 auth_failed`、`3 replay`（保留）、
`4 json_invalid`、`5 too_large`、`6 busy`。主机对超时或拒绝只做有限重试，
不会无限快速写入。

helper 连续 3 次无法读取本机缓存时会主动结束 GATT 会话，使固件立即从
`LIVE` 降为缓存/离线状态，然后按 1/2/4…秒、最多 30 秒退避重新扫描；只有
至少一次有效快照得到 ACK 后，重连退避才会恢复为 1 秒。这样伪装 UUID、
错误 token 或孤儿 helper 都不会制造无限的“假 LIVE”。

### 👁️ BLE 隐私边界

当前固件未启用 NimBLE link-layer security、OS pairing 或 bonding。pairing
token 是应用层共享密钥，不等于 Windows 蓝牙设置中的“已配对设备”。
双向 HMAC 能验证双方持有 token，并防止未持钥者伪造有效快照；每个完整
消息后轮换的 challenge 可防止已完成 authenticated stream 被原样复用，
sequence 本身不是独立的重放保护。但 HMAC **不加密** JSON，附近的被动
监听者仍可能读取建立连接后的额度内容，主动干扰者也可以阻断连接。

因此当前 BLE 和明文 HTTP 都面向物理环境与局域网相对可信的场景。不要在
额度本身属于敏感信息时把 BLE 当作加密信道。后续若启用 LE Secure
Connections，仍应保留应用层 HMAC，分别承担链路机密性和设备/消息身份。

## 🏷️ 套餐标签边界

`account/read` 会提供 `planType`（例如 `pro`），但它不区分 Pro 5x 与
Pro 20x。`account/rateLimits/read` 还可能提供可选的 `individualLimit`；
它表示有效月度 credit limit，而不是套餐 entitlement 或倍数。主机默认把
`planType` 映射为 `PRO`/`PLUS`，不会按百分比、窗口长度、月度 credit
limit 或历史用量猜测倍数。用户确认套餐后可用以下任一方式覆盖：

```powershell
$env:METER_PLAN_LABEL = "PRO 20X"
powershell -ExecutionPolicy Bypass -File .\scripts\start-host.ps1 `
  -Transport auto -Bind 0.0.0.0

# 或
powershell -ExecutionPolicy Bypass -File .\scripts\start-host.ps1 `
  -Transport auto -Bind 0.0.0.0 -PlanLabel "PRO 20X"
```

`-PlanLabel` 优先；自动启动脚本同样接受该参数。覆盖值最多 20 个 ASCII
字符，开头和结尾必须是字母或数字，并会转为大写，通过 `/api/device` 的
`planLabel` 字段送到设备。对于显式 profile，`add-account.ps1 -PlanLabel` 会存入安全的
profile 元数据，并只对该账号优先于主机级默认值。

## 🗺️ 后续优先级

1. **USB CDC 后备链路**：按 VID/PID 与芯片 ID 发现，不依赖动态 COM 口。
2. **设备按钮请求刷新**：增加有认证的 control message，主机负责去抖、
   冷却和合并请求，不能让按钮直接高频查询 app-server。
3. **本地托盘与诊断**：汇总上游刷新、各链路、ACK、重连和日志导出。
4. **趋势/burn rate**：主机保存稀疏本地历史；详情页显示预测，首页不加杂项。
5. **签名 OTA**：校验板型、版本、签名并保留失败回滚/串口恢复路径。
6. **多设备绑定**：每台设备独立密钥、allowlist、撤销和最近在线状态。

多设备绑定前，不应让 helper 仅凭共享 service UUID 向任意多台设备发送；
OTA 前也不应把未签名固件下载直接接入当前自动启动服务。
