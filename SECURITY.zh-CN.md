# 🛡️ 安全策略

[English](SECURITY.md) | **简体中文**

## 📦 支持范围

| 版本 | 安全修复 |
| --- | --- |
| `main` | 支持 |
| 最新 GitHub Release（正式发布后） | 支持 |
| 旧 release、tag 与历史提交 | 不单独维护 |

除非另有明确说明，tag 与 release 不代表长期受支持的发布分支。安全修复会
优先进入 `main`，再由维护者决定是否制作新发布版本。

## 🔒 私下报告漏洞

请使用本仓库私密的
[Report a vulnerability](https://github.com/waveshareteam/codex-meter/security/advisories/new)
流程。仓库已启用 GitHub Private Vulnerability Reporting，报告者可以直接向
仓库管理员提交结构化报告，而无需创建公开 issue。不要在公开 issue、
discussion、日志或截图中披露漏洞、凭据、配对令牌、个人额度数据、可复用的
攻击步骤或未脱敏日志。

报告请包含受影响版本、主机/固件环境、复现条件、实际影响和建议缓解方式。
维护者确认问题并准备好修复与升级说明后，再协调公开披露。项目目前不承诺
固定响应 SLA，但会尽快确认可复现的安全报告。

## 🧱 当前安全边界

- OpenAI 登录信息、OAuth 令牌和浏览器 Cookie 不会写入 ESP32；主机只把
  精简额度快照发送到设备。
- Wi-Fi `/api/device` 使用 nonce 与 HMAC-SHA256 做双向认证和完整性校验，
  但 HTTP payload **仍是明文**。只应监听受信任的专用局域网。
- BLE v1 使用 challenge、双向持钥证明和快照 HMAC，但当前未启用 BLE
  链路层加密、OS pairing 或 bonding。HMAC 不提供机密性，附近监听者仍可能
  看到连接后的额度 JSON。
- 配对令牌是 Wi-Fi 与 BLE 的共享密钥，应像密码一样保护。不要通过 issue、
  日志、URL、BLE 广播或截图传播。
- 无线干扰、阻断、蓝牙拥塞、上游服务不可用及受信任电脑本身失陷，不属于
  当前协议能够完全消除的风险。

更完整的协议与威胁边界见
[docs/transport.zh-CN.md](docs/transport.zh-CN.md)。
