# Device login: synthetic preview only

Production device login is unavailable. Neither the firmware UI nor its build
registers a device-login provider. The SDL preview is a separate local executable
with no network or persistent storage. Its `.invalid` URL and `DEMO-ONLY` code
are fixtures, not credentials. Do not enter them on a real site.

The intended owner flow is to start on the display, type its provider-issued
code on the official site on a phone or computer, and wait for the display to
confirm secure storage. After a reboot, the device alone must reconnect, read
and refresh that session, and show real quota with the phone and computer off.
Neither the preview nor the host test demonstrates those production steps.

## Try the fixture

```sh
scripts/test-codex-device-login.sh
cmake -S ui-simulator -B ui-simulator/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build ui-simulator/build
ui-simulator/run-device-login-preview.sh ui-simulator/build
```

Click **Start preview**, then **Cancel**; the code and URL disappear. The source
of the code is the injected fixture, not a generator. The host test injects
pending, slow-down, denial, cancellation, expiry, malformed responses, and
storage failure/success. The persistence callback is mocked: success means the
callback reported a durable commit, not that protected storage survived reboot.

## Gate 0 remains open

[Codex App Server](https://learn.chatgpt.com/docs/app-server#authentication) documents managed
device-code login and `account/rateLimits/read` on a running Codex process, not
an HTTPS API for standalone MCU clients. [Sign in with ChatGPT registration](https://developers.openai.com/siwc/token-sharing-open-source/sign-in)
documents public clients using browser authorization-code/PKCE with a loopback
callback. Its [Codex app-server recipe](https://developers.openai.com/siwc/token-sharing-open-source/codex-app-server)
uses the issued token for Responses inference. OpenAI's [inference documentation](https://developers.openai.com/siwc/token-sharing-open-source/models-and-inference)
explicitly says not to use those tokens with ChatGPT backend API routes.
No documented path matching both the owner device-code flow and direct quota
for this display was found. See [Gate 0](GATE-0.md).
