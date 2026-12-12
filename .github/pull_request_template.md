## 📝 Summary

<!-- Explain the problem solved and any user-visible changes. -->

## 🧩 Scope

- [ ] Windows / Node host
- [ ] Python BLE helper
- [ ] Device firmware, BSP, or Kconfig
- [ ] LVGL / SDL UI
- [ ] Documentation or CI

## ✅ Verification

<!-- List commands and results, plus the reason for any skipped checks. -->

- [ ] `npm test`
- [ ] `npm run test:docs`
- [ ] Python BLE tests
- [ ] Firmware host tests
- [ ] SDL simulator review
- [ ] ESP-IDF build for the current reference target, when applicable
- [ ] On-device validation on every affected hardware target
- [ ] `git diff --check`

## 🖼️ Screenshots and compatibility

- [ ] For added, changed or removed display screens: I completed the [Screen lineup review](../CONTRIBUTING.md#display-screens-and-screen-lineup) for phone and companion. Screenshots/test results are below, or I explain why the editor is unaffected.

<!-- Include overview/detail screenshots for UI changes. Describe host/firmware compatibility for protocol changes. -->

## 🔐 Security checklist

- [ ] No passwords, pairing tokens, `host.json`, OAuth data, cookies, private logs, or local runtimes are committed
- [ ] No upstream retry loop without backoff or unauthenticated control endpoint was added
- [ ] Affected README, `docs/transport.md`, and Kconfig documentation is updated
